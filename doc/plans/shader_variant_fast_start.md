# Shader variants: fast start with a generic shader, optimized variants in the background

Status: in progress

Requirements for starting the editor on a small set of generic shaders that
choose their behavior with run-time branches, and for building the
preprocessor-specialized variants of the current variant system
(`doc/erhe/shader_variants.md`) on throttled background threads, switching
each draw to its specialized variant once that variant is ready. It extends
`doc/erhe/shader_variants.md` and `doc/editor/prewarm.md`. The design that
meets it is `doc/plans/shader_variant_fast_start_design.md`. Both are built
on Vulkan and Metal 4 and verified in the final pass ("Measured"); the
follow-ups are in `doc/plans/open_items/performance.md`.

## Why

The first start of the editor (empty `spirv_cache/` and `pipeline_cache/`)
compiles every variant `prewarm_all()` gathers, synchronously, before the
first frame: GLSL -> SPIR-V (glslang) and the shader module, one per
`Shader_key` in use, and the shadow caster pipelines of the shadow nodes
that exist. The first frames then create the color pass pipelines at their
first bind. The number of keys grows with every axis of `Shader_key`, so the
start time grows with the axes and the content. A variant first needed after
startup (a material edit, a new graphics preset value, a debug mode)
compiles synchronously on the frame that needs it and stalls that frame.

## Terms

- **Specialized variant**: a shader of the current system, one per
  `Shader_key`, its axes resolved by the preprocessor.
- **Generic shader**: a shader that serves many `Shader_key`s, reading the
  values of the axes it covers at run time (from the material, light and
  draw data) and branching on them.
- **Run-time axis**: a `Shader_key` axis the generic shader reads at run
  time. **Compile-time axis**: an axis that stays a preprocessor define in
  the generic shader too, so each of its values is a generic shader of its
  own.
- **Generic key**: a `Shader_key` reduced to its compile-time axes; it
  selects the generic shader of a draw.
- **Build** of a shader: the SPIR-V of each stage, the backend's shader
  object (the `VkShaderModule`s on Vulkan, the MSL library and its function
  descriptors on Metal 4) and the pipelines of R6. A shader is **ready**
  when its build is complete.
- **Queue**: the specialized variants waiting for their build or being
  built (R6). It **drains** when it holds none.
- **Start time**: the time from process start to frame 12
  (`Main loop: completed frame 12` in `logs/log.txt`). With a scene that a
  startup script opens (Bistro), the 12 frames count from the first frame
  at which the scene load is idle.
- **Cold start**: a start with no `spirv_cache/` and no `pipeline_cache/`
  and with the driver's own on-disk shader cache off where the driver has a
  switch for it (Mesa: `MESA_SHADER_CACHE_DISABLE=true`, `doc/testing.md`).
  **Warm start**: the start that follows a run whose queue drained, with
  the caches that run left.

## Scope

- S1. The editor on the Vulkan and Metal 4 backends, desktop.
- S2. The standard shader (`res/shaders/standard.{vert,frag}`) through
  `Shader_variant_cache`, and the pipelines made from its variants.
- S3. The editor on OpenGL, on the Metal backend and on Quest keeps today's
  behavior, the `specialized_only` path of R15. The OpenGL backend compiles the same
  variants through `Shader_variant_cache` (`glCompileShader` in
  `gl_shader_stages_prototype.cpp`); its background build needs worker
  contexts (`doc/plans/gl_worker_contexts.md`) and is later work.
- S4. The other startup programs (`renderers/programs.cpp`) keep their
  set; their stages compile in parallel (R23). This work adds no startup
  program: every shader it adds is built
  through `Shader_variant_cache` on demand.
- S5. The example programs that draw the standard shader through
  `erhe::scene_renderer` (`src/example` and the like) run `specialized_only`
  (R15), which is the library's default.

## Facts the requirements rest on

- `Shader_variant_cache::get()` is callable from any thread and compiles
  outside its mutex; `Spirv_cache` is thread safe (each call reads or
  writes its own files). The SPIR-V cache (`spirv_cache/`) persists
  compiled shaders on every backend that compiles through glslang.
- The editor's prewarm passes no warmup target to
  `prewarm_standard_variants()`, so it warms shader modules for the color
  passes and pipelines for the shadow casters alone
  (`doc/editor/prewarm.md`).
- Under a shader debug mode the varying set of a key depends on the vertex
  format alone (`apply_shader_debug_varyings()`).
- The clustered light path (`LIGHT_SHADING_CLUSTERED`) reads the light
  counts and the light lists at run time and sums the same lights in the
  same order as the loop path; its light count axes are 0.
- The layer mix fetches its textures under a run-time branch with explicit
  gradients taken in uniform control flow (`sample_texture_grad()`).
- The pipeline a standard shader draw binds is a `Render_pipeline` of the
  pass's `Base_render_pipeline`, made by `get_pipeline_for()` at the first
  draw with its shader stages (and their reload serial), pipeline state,
  vertex input and render pass format (attachment formats, sample count,
  view mask) and kept in that `Base_render_pipeline`. `get_pipeline_for()`
  is callable from any thread; of two creations of one key the first one
  stored is kept.
- Vulkan pipelines are created whole (`vkCreateGraphicsPipelines`, against
  a render pass compatible with the format), with viewport, scissor and
  depth bias as the only dynamic state. `Device::warmup_render_pipeline()`
  makes and destroys a `Render_pipeline`: it fills the driver's
  `VkPipelineCache` alone, so the first draw after it creates its pipeline
  from that cache.
- The one `VkPipelineCache` is read from and written to `pipeline_cache/`
  and gathers the pipelines of every run (`doc/erhe/vulkan_backend.md`
  "Pipeline cache persistence").
- Metal 4 compiles the pipeline state of a `Render_pipeline` synchronously
  at its construction through the device's `MTL4::Compiler`
  (`metal4_pipeline_compiler.cpp`), which is thread safe.
- The Metal 4 pipeline archive holds the pipelines the last run created
  and is written at device destruction (`doc/erhe/metal4_backend.md`
  "Pipeline archive"). The Metal backend keeps no pipeline state across
  runs.
- The editor has a foreground and a background executor; an owner of
  background work registers a `Background_work_owner`, which
  `get_async_status` reports per owner and in `background_idle`
  (`doc/editor/editor.md` "Worker executors").

## Requirements

### Generic path

- R1. Before its first frame the editor builds, of the standard shader,
  only generic shaders: those of the generic keys of the init walk
  (`doc/editor/prewarm.md`), apart from the keys that resolve as under
  `specialized_only` on every path (the measurement modes and the SDF
  raymarch, design D0.8). The specialized variants are built by R6, those
  of a scene opened after init by its scene walk (R10).
- R2. Each `Shader_key` axis is classified as run-time or compile-time, and
  the classification is part of the axis definition (the
  `ERHE_SHADER_BOOL` / `ERHE_SHADER_INT` X-macro lists). An axis is
  compile-time when one of its values changes the shader interface: the
  vertex attributes read or their decoding, the varyings, the fragment
  outputs, the declared blocks and samplers or their bindings, a layout
  qualifier (`early_fragment_tests`), a type or extension the device must
  support, or the source text itself. These are: the vertex format's
  attribute and encoding axes (`VERTEX_*_ENCODING`, `USE_SKINNING`,
  `USE_WIND_VERTEX_STREAM`, `USE_LAYER_WEIGHT_STREAM`), the varying axes
  (`USE_VERTEX_VARYING_*`), the pass kind (color, depth-only, shadow
  distance / cube / tint, ID render, PVS, brush preview, points, SDF
  raymarch, `OVERDRAW`), the multiview view count, `FP16_PATHS` and the
  device capability defines. In a generic key a varying axis whose
  condition reads a run-time axis is set from the vertex format alone.
  Every other axis is classified by the measurement M1.
- R3. The shader debug mode is a compile-time axis of the generic shader:
  the generic shaders with `Shader_debug::none` and the generic shaders of
  each debug mode are separate shaders. A debug mode's generic shader is
  built when a view first selects the mode (R10).
- R4. A draw whose specialized variant is not ready draws with the generic
  shader of its generic key. Its image matches the specialized variant's
  image within 4/256 per channel at every pixel, compared on the 8-bit
  values of the rendered image and checked by R20. The differences the
  implementation produces are measured and recorded here, and the
  tolerance is reviewed against them.
- R5. The generic shader and the specialized variants of a draw bind the
  same buffers with the same layouts, so a switch between them (R9)
  changes the shader and the pipeline alone. The values the generic shader
  branches on reach it through those buffers (material buffer, light
  block, draw / primitive record), in fields added to their records where
  one is missing (`doc/erhe/gpu_coding_rules.md`).
- R25. A texture fetch or a screen-space derivative that the generic
  shader runs under a run-time branch takes explicit gradients computed in
  uniform control flow, as the layer mix does.
- R26. The clip-space position of a vertex is bit-identical between the
  generic shader and every specialized variant of its key, in every pass,
  so passes of one frame that draw a mesh on different paths agree in
  depth.
- R27. A generic shader whose build fails draws with the error shader, as
  a failed variant does today, and the failure is logged once with the
  generic key. Its specialized variants are built and replace it (R9).

### Optimized path

- R6. After the first frame, the editor builds the specialized variants of
  the keys in use on background threads: SPIR-V, shader object and one
  pipeline per pipeline state, vertex input, render pass format and sample
  count the key is drawn with.
- R7. The background build runs on the background executor
  (`doc/editor/editor.md` "Worker executors") with at most a configured
  number of concurrent builds (setting; default from M3: one per
  background worker; at most the executor's worker count). The queue is a `Background_work_owner`. At
  shutdown the queued builds are dropped and the running ones are awaited.
- R8. The queue is the owner's own pending list, ordered by need: keys
  drawn in a visible view first, then the other keys of the loaded scenes,
  then the remaining prewarm keys (content library materials, previews).
  The order is evaluated at each frame boundary, for the builds that start
  before the next one. A key that has left all three classes before its
  build starts leaves the queue.
- R9. A specialized variant replaces the generic shader for its draws at a
  frame boundary, on a frame after it is ready. The completion of the
  build drives the switch: the owner of each cached shader resolution
  (bucket, draw list) is told of the ready key and re-resolves that key
  alone. On the main and render threads the switch compiles nothing: the
  shader object is the one the build made, and each pipeline bound for the
  first time is the build's own object or is created from the backend's
  persistent pipeline cache (R12). The number of keys switched in one
  frame is bounded so that R18 holds.
- R10. A key first needed after startup (material edit, preset change,
  debug mode) draws with its generic shader on that frame and is queued
  for its specialized variant in the class R8 gives it, when its generic
  shader is built; a key whose generic shader is not built builds its
  specialized variant in that frame instead, with the frame's other new
  keys in parallel (step 20g: a generic pipeline costs 290-345 ms, a
  specialized variant 18-166 ms).
  The keys of a scene opened after init are the exception: its scene walk
  builds their specialized variants in parallel before the scene's first
  draw, and they draw no generic shader (step 14b, measured in "Need walk
  at scene open": a generic stand-in costs each key its own pipelines at
  the first draw).
- R11. A specialized variant whose build fails keeps its draws on the
  generic shader, and the failure is logged once with the key. A hot
  reload (R14) queues it again. A key without a generic shader - a key of
  a scene walk or an edit frame (R10) or one that resolves as under `specialized_only`
  (R1) - has no stand-in: a failed build draws the error shader, as on
  `specialized_only`, until an edit that fixes the source builds it again.
  Ruling (orchestrator, 2026-12-27, for the user's review): the scene
  walk's keys keep no stand-in, since a stand-in would cost each of them
  the generic shader and pipelines the scene walk exists to avoid.

### Persistent caches

- R12. Every pipeline built for a generic shader or a specialized variant
  goes through the backend's persistent pipeline cache: the
  `VkPipelineCache` on Vulkan and the pipeline archive on Metal 4.
- R28. The persistent pipeline cache keeps the pipelines of earlier runs
  through a run that does not build them: a `generic_only` run and a run
  that ends before its queue drains leave the next start as warm as they
  found it. On Metal 4 this changes what the archive keeps.
- User direction 2026-12-27: the shader and pipeline caches keep their own
  storage (`spirv_cache/`, `pipeline_cache/`), not coupled with scenes;
  editor and prepared assets may also carry compiled shaders and pipeline
  data. A scene's library materials decide only which keys build early.
- R13. With warm caches, startup takes the path that M2 measures as the
  fastest start: begin on the generic shaders and switch (R9), or build
  the cached specialized variants before the first frame. The choice is
  made per key: a key whose specialized variant the caches do not hold
  starts on its generic shader (R1) on either path. M2 states how the
  editor tells before the first frame that the caches hold a key.

### Hot reload

- R14. A saved edit of a shader source reloads the generic shaders built
  from it at once and re-queues the specialized variants built from it;
  draws use the reloaded generic shader until their reloaded specialized
  variant is ready. A build that started before the reload is discarded
  when it completes.

### Control and observation

- R15. A setting of the editor's graphics settings selects the path:
  `generic_then_specialized`, `generic_only`, `specialized_only`
  (synchronous build before use, prewarm before the first frame; the
  default of `Shader_variant_cache` itself). The editor's default is
  `generic_then_specialized` (user ruling 2026-12-27: edit stalls come
  before its slower start, measured in M3 "Concurrency and default
  path") on Vulkan and on Metal 4 ("Metal 4"), `specialized_only` on
  OpenGL and Metal (S3). The setting is readable and
  writable over MCP, and a change takes effect on the next frame:
  `generic_only` empties the queue, `specialized_only` builds the keys in
  use synchronously.
- R16. The editor reports the build state: the queued, building, ready and
  failed counts, and per key its state and whether its draws use the
  generic shader or the specialized variant. The variant browser shows it,
  `get_async_status` carries the counts through R7's owner, an MCP query
  lists the keys, and the log carries one summary line each time the queue
  drains (variants built, failed, time since the queue last was empty).
  Every build logs the `Shader_variant_cache miss` line, naming its shader
  as generic or specialized.
- R17. Automated runs wait for the queue to drain through
  `get_async_status` or the summary log line (AGENTS.md "Waiting for the
  editor"); a check that compares images selects `generic_only` or
  `specialized_only` explicitly (R15).

### Frame-time budget

- R18. While the queue is not empty, every frame's main loop tick
  (`duration_ms` of `get_frame_ticks`) stays within 10 ms of the
  baseline: the median tick of the same view, on the same path, with the
  queue empty. The tick covers work outside the phase terms, such as a
  hot reload; the `main_ms` and `render_ms` columns
  (`doc/editor/editor.md` "Phase timing") attribute a long tick to its
  thread. It is measured in the default scene and in Bistro, Release
  build, wall-clock run, over the frames from the first
  frame to the drain and over the frames that follow a material edit, a
  preset change and a hot reload. The frames that switch variants (R9) are
  among them. The queue's concurrency (R7), the lowered priority of the
  background workers and the switch limit keep the build inside this
  budget; M3 measured no need for a per-frame pace rule. User ruling
  2026-12-28: the shadow filter preset change (114 ms Vulkan, 327 ms Metal
  4) and a shader file edit on Metal 4 (3.9 s) miss R18; they are a
  follow-up (`doc/plans/open_items/performance.md`).
- R19. The editor runs fluently on the generic shaders: with
  `generic_only`, at rest, the GPU time of the viewport and of the shadow
  passes stays within 1.5 times that of the same view with
  `specialized_only`, and every frame's time within 10 ms of the median
  frame time of the same view with `specialized_only`, in the default
  scene and in Bistro, Release build. The generic shaders' GPU frame time
  is part of M1 and enters the classification of R2. Ruling (orchestrator,
  2026-12-27, for the user's review): the 1.5 bound; step 15a measured
  1.09 (default) and 1.22 (Bistro) for the viewport, where step 15's
  discard in every generic color shader had reached 2.0 in Bistro.

### Verification

- R20. A test renders the default scene and a set of test scenes with
  `generic_only` and with `specialized_only` through `render_scene_image`
  and compares the images under the R4 tolerance. The scenes together draw
  every value of every run-time axis (of a count axis: 0, 1 and more than
  1) and every shader debug mode; the test
  reads the axis lists (R2) and fails for a run-time axis value no scene
  draws. Ruling (orchestrator, 2026-12-27, for the user's review): the
  selection mask is not compared (no MCP tool reads the selection
  stencil); the id-buffer and tint comparisons cover the alpha-test and
  screen-door discards on both paths.
- R21. A cold start and a warm start measurement report, per S1 backend
  and per path of R15, the start time and the time until the queue drains,
  in the default scene and in Bistro. The record names the machine, the
  driver and the driver cache switch used; the results are recorded in
  this plan before the work is considered done.
- R29. A test edits a material so that its key changes, on
  `generic_then_specialized`, and checks from the log that the frame of
  the edit builds no specialized variant (R10) and that the variant is
  ready after the drain (R16).

### Pipeline bringup

- R22. The cold start time is broken down into GLSL -> SPIR-V compile,
  shader object creation, pipeline creation and the rest of init, per S1
  backend; the breakdown is recorded here and repeated after each change
  this work makes (M4).
- R30. No numeric cold start target (user ruling 2026-12-26): the final
  pass reports the R21 table against the step 3 baseline, and the user
  judges the gains.
- R23. The startup builds run in parallel on the foreground executor
  during init, on every path of R15: the SPIR-V compiles of the prewarm
  and of the startup programs (S4), the shader objects and the pipelines.
- R24. Each pipeline bringup technique of M4 that lowers the start time on
  a backend, with R4 and R18 kept, is adopted on that backend, behind a
  `Device_info` capability flag set at device init.

## Measurements that decide the design

- M1. Axis classification (R2). The candidate run-time axes are the axes
  R2 does not name:
  - material: the bound samplers and their texgen modes,
    `IDENTITY_TEXTURE_TRANSFORM`, `NORMAL_TEXTURE_ENCODING`, the BxDF
    model, the blending mode within a pass kind, circular brushed metal,
    detail blend and its noise space, layer materials with height blend
    and wetness, macro variation;
  - mesh: `WORLD_SPACE_VERTICES`, `USE_WIND`;
  - environment: the light counts per type (the clustered path is their
    existing run-time form), `LIGHT_SHADING_CLUSTERED`, shadow filter,
    bias, technique and depth bits, `USE_SHADOW_TINT`, `USE_DDGI`,
    `USE_LIGHTMAP`, `FLAT_DRAW_COLOR`, `SOLID_WIREFRAME`, specular
    anti-aliasing, `OVERDRAW_WEIGHT`.

  Each candidate is first checked against the interface rule of R2 in the
  shader source; one that fails it is compile-time. For each of the
  others, measure on the default scene and Bistro: the number of generic
  shaders and the cold start time with the axis run-time versus
  compile-time, and the GPU frame time of the generic shader against the
  specialized variants. An axis is run-time where it lowers the start time
  and R19 holds; the results and the chosen classification are recorded
  here.
- M2. Warm-start strategy (R13): start time with warm caches for "generic
  first, then switch" and "cached specialized variants before the first
  frame", on Vulkan and Metal 4, and the cost of telling that the caches
  hold a key: a `Spirv_cache` lookup of each stage, and whether device init
  loaded a persistent pipeline cache of this driver build. The pipeline
  states a key is drawn with are known from its draws alone, so the test
  covers the cache as a whole and no single pipeline.
- M3. Default background concurrency (R7): the largest number of
  concurrent builds that meets R18 on the measuring machine, and the time
  until the queue drains with it.
- M4. Pipeline bringup techniques (R24), each measured for start time and
  for the frame time of the drawn result, on the default scene and Bistro:
  - Vulkan graphics pipeline libraries (`VK_EXT_graphics_pipeline_library`):
    vertex input, pre-rasterization, fragment shader and fragment output
    built separately and linked fast, the optimized link built in the
    background (R6).
  - Vulkan shader objects (`VK_EXT_shader_object`) for the generic shaders.
  - Extended dynamic state (`VK_EXT_extended_dynamic_state` 1 to 3): cull
    mode, depth test / write / compare, blend state and the like as dynamic
    state, so fewer pipelines differ.
  - Fewer render pass format and sample count combinations among the
    targets that draw the standard shader.
  - Color pass pipelines of the startup builds created during init, from
    warmup targets (`Forward_renderer::Warmup_target`), against creation at
    the first bind.
  - Metal 4: asynchronous pipeline compiles on the compiler, and compiled
    functions reused across pipelines that share a stage.

## Measured

### Setup

Vulkan on one machine: Intel Core Ultra 9 290HX Plus, NVIDIA GeForce RTX
5070 Laptop GPU, NVIDIA driver 620.73.04, Linux; the Release tree
`build/Ninja_Vulkan_Box3D_Release_clang23`, path `specialized_only`
(today's behavior). Cold runs set `__GL_SHADER_DISK_CACHE=0` (and
`MESA_SHADER_CACHE_DISABLE=true`); warm runs keep the driver cache on.
Bistro is `res/editor/assets/bistro_lights_compressed/bistro_lights_c.gltf`,
opened by the bench's `--commands` startup script. Five runs per case; a
cell is the median with the range in parentheses. The command lines, which
later measurements repeat:

```
python3 scripts/shader_start_bench.py --editor build/Ninja_Vulkan_Box3D_Release_clang23/bin/editor --runs 5 --case both --vk-driver-files /usr/share/vulkan/icd.d/nvidia_icd.json --vk-layers-disable '~implicit~'
python3 scripts/shader_start_bench.py --editor build/Ninja_Vulkan_Box3D_Release_clang23/bin/editor --runs 5 --case both --scene res/editor/assets/bistro_lights_compressed/bistro_lights_c.gltf --vk-driver-files /usr/share/vulkan/icd.d/nvidia_icd.json --vk-layers-disable '~implicit~'
python3 scripts/shader_start_bench.py --editor build/Ninja_Vulkan_Box3D_Release_clang23/bin/editor --key-census [--scene <Bistro>] --vk-driver-files /usr/share/vulkan/icd.d/nvidia_icd.json --vk-layers-disable '~implicit~'
```

### R22 breakdown, Vulkan, serial startup builds (implementation step 3)

The build terms are summed over threads; every startup build runs on the
main thread here, so they add up to wall time. Rest of init is the start
time less the four build terms. The Bistro terms are those of the
`Session builds:` line (the scene loads after frame 12).

| scene | case | start s | drain s | SPIR-V compile ms (count) | SPIR-V cache hits ms (count) | shader objects ms (count) | pipelines ms (count) | rest of init ms | prewarm_all ms | longest render_ms to drain |
|---|---|---|---|---|---|---|---|---|---|---|
| default | cold | 8.71 (8.52-9.38) | 8.73 (8.62-9.42) | 5314 (4919-5978) (649) | 0 (2) | 49 (46-50) (651) | 474 (462-478) (25) | 2883 (2859-3076) | 5030 (4539-5673) | 381 |
| default | warm | 1.31 (1.24-1.62) | 1.40 (1.30-1.70) | 0 (0) | 228 (213-292) (651) | 64 (57-78) (651) | 3 (2-3) (25) | 1011 (971-1271) | 321 (299-413) | 34 |
| Bistro | cold | 6.96 (6.85-7.64) | 6.94 (6.83-7.63) | 998 (953-1066) (135) | 0 (2) | 6 (6-7) (137) | 1329 (1292-1572) (29) | 4613 (4599-5223) | 176 (175-193) | 1499 |
| Bistro | warm | 2.78 (2.73-2.79) | 2.76 (2.71-2.78) | 0 (0) | 29 (28-30) (137) | 8 (8-9) (137) | 44 (43-48) (29) | 2698 (2645-2707) | 11 (11-11) | 109 |

- Default scene: `prewarm_all()` builds 277 keys (554 of the 649 SPIR-V
  compiles, about 18 ms a key) and is 58 % of the cold start. The other
  95 compiles are the startup programs: the 6 of `renderers/programs.cpp`
  and the renderers' own.
- Bistro: the prewarm runs before the startup script's scene load, walks
  no scene root and builds the 9 preview keys alone. The scene's 11 keys
  compile synchronously at their first draw, with 16 of the 29 pipelines
  (about 1.2 s): pipeline creation is Bistro's largest build term, and
  that first draw is a 1.5 s frame.
- Rest of init is 1.9 s longer cold than warm in both scenes. The cold
  log places that time after the SPIR-V store of each compute stage of
  the startup programs: compute pipeline creation, which the
  `render_pipeline` counter (graphics pipelines only) does not count.
- The `shader_session_programs` statistics jobs (two at a time on the
  background executor) start at the first main-loop frame, so they never
  overlap `prewarm_all()`. Cold default: busy until 26.9 s (25.6 - 27.2),
  18 s past the start, overlapping only the 25 pipelines of frames 1 - 12.
  Cold Bistro: busy from 3.5 s to 7.3 s, overlapping the scene's
  first-draw builds. Two jobs on 24 hardware threads plausibly slow the
  main thread's builds little; no run measures them apart. Warm: the statistics come from
  `spirv_cache/` and the jobs are done by the first frame.

### R22 breakdown, Vulkan, parallel startup builds (implementation step 3a)

The same setup and command lines as step 3. `prewarm_all()` collects its
keys, builds them with `erhe::task::for_each_index()` on the foreground
executor and walks again (`doc/editor/prewarm.md` "Two passes"); the
programs of `renderers/programs.cpp` build the same way. The build terms
are summed over threads, so they no longer add up to wall time and the
rest of init is not their difference: the table gives the wall time of
`prewarm_all()` and of init before it (first log line to `Init: prewarm
shader variants`) instead. Compute pipelines are their own counter now.

| scene | case | start s | drain s | SPIR-V compile ms (count) | SPIR-V cache hits ms (count) | shader objects ms (count) | render pipelines ms (count) | compute pipelines ms (count) | prewarm_all ms | init before prewarm ms | longest render_ms to drain |
|---|---|---|---|---|---|---|---|---|---|---|---|
| default | cold | 3.98 (3.87-4.06) | 4.01 (3.91-4.10) | 10582 (10378-10981) (649) | 0 (2) | 85 (81-89) (651) | 497 (448-508) (25) | 1535 (1522-1647) (33) | 472 (463-495) | 2989 (2948-3094) | 399 |
| default | warm | 0.93 (0.92-0.94) | 1.00 (1.00-1.00) | 0 (0) | 488 (469-523) (651) | 73 (71-81) (651) | 3 (2-3) (25) | 3 (3-3) (33) | 42 (41-43) | 829 (818-836) | 34 |
| Bistro | cold | 5.71 (5.66-5.73) | 5.69 (5.65-5.71) | 1082 (1070-1119) (135) | 0 (2) | 5 (5-5) (137) | 1022 (1004-1035) (29) | 1470 (1459-1475) (33) | 37 (35-38) | 2842 (2825-2874) | 1136 |
| Bistro | warm | 2.41 (2.36-2.43) | 2.40 (2.35-2.42) | 0 (0) | 31 (29-34) (137) | 6 (6-7) (137) | 31 (30-35) (29) | 3 (3-4) (33) | 3 (3-3) | 821 (806-829) | 78 |

- The build counts equal step 3's in every case, and a cold Debug run
  lists the same 277 keys as a serial run (the trace dumps of
  `Shader_variant_cache miss key:`).
- Default scene, cold: `prewarm_all()` takes 0.47 s for its 277 keys
  (5.03 s serial, 10.7 times faster on 24 hardware threads) and the cold
  start falls from 8.71 s to 3.98 s. Warm: 1.31 s to 0.93 s.
- The 33 compute pipelines of the startup renderers take 1.5 s cold, one
  after the other on the main thread during init; they are most of the
  2.2 s by which init before the prewarm is longer cold than warm, and the
  largest serial build term left. The rest is the SPIR-V compiles of the
  startup programs outside `renderers/programs.cpp`, still serial.
- Bistro: the scene's keys still compile at their first draw, beside 16
  of its pipelines (the 1.1 s frame); cold start 6.96 s to 5.71 s, warm
  2.78 s to 2.41 s.
- The Bistro runs name the scene file of the main clone with `--scene`,
  since the asset is not tracked.

### R22 breakdown, Vulkan, parallel renderer programs (implementation step 3b)

The same setup and command lines as step 3. The renderers that own compute
pipelines build their programs in one `erhe::task::Parallel_batch` on the
foreground executor during init (`doc/editor/prewarm.md` "Renderer
programs"); everything else is as in step 3a. Columns as in step 3a.

| scene | case | start s | drain s | SPIR-V compile ms (count) | SPIR-V cache hits ms (count) | shader objects ms (count) | render pipelines ms (count) | compute pipelines ms (count) | prewarm_all ms | init before prewarm ms | longest render_ms to drain |
|---|---|---|---|---|---|---|---|---|---|---|---|
| default | cold | 2.30 (2.29-2.56) | 2.40 (2.30-2.61) | 10595 (10422-16838) (649) | 0 (2) | 80 (67-84) (651) | 424 (419-431) (25) | 2740 (2666-2789) (33) | 460 (451-700) | 1415 (1411-1437) | 340 |
| default | warm | 0.92 (0.91-0.95) | 1.00 (0.99-1.00) | 0 (0) | 525 (494-561) (651) | 79 (78-83) (651) | 3 (3-12) (25) | 8 (6-23) (33) | 43 (42-44) | 820 (811-848) | 34 |
| Bistro | cold | 4.23 (4.19-4.24) | 4.22 (4.18-4.22) | 1348 (1276-1394) (135) | 0 (2) | 6 (5-6) (137) | 1005 (1004-1021) (29) | 2700 (2600-2718) (33) | 36 (30-39) | 1380 (1370-1381) | 1144 |
| Bistro | warm | 2.38 (2.36-2.40) | 2.37 (2.35-2.39) | 0 (0) | 45 (38-49) (137) | 8 (7-16) (137) | 35 (31-41) (29) | 13 (4-19) (33) | 4 (3-5) | 808 (803-821) | 79 |

- The build counts equal steps 3 and 3a in every case.
- Cold: init before the prewarm falls from 2.99 s to 1.42 s (default) and
  from 2.84 s to 1.38 s (Bistro), 0.6 s above the warm start's 0.82 s; the
  cold start falls from 3.98 s to 2.30 s (default) and from 5.71 s to
  4.23 s (Bistro). The compute pipelines' summed time rises from 1.5 s to
  2.7 s, created side by side.
- Warm: unchanged within the spread (0.93 to 0.92 s, 2.41 to 2.38 s); the
  warm builds were short already.
- Bistro: the scene's keys and 16 of its pipelines still build at their
  first draw (the 1.1 s frame), now the largest serial build left.

### Key census (M1 part one)

Distinct `Shader_key`s of a cold `specialized_only` run, with the varying
axes (`USE_VERTEX_VARYING_*`) and the named axes removed. Removing the
varying axes alone removes no key in either scene (default 277, Bistro
20).

| removed | default keys | default reduction | Bistro keys | Bistro reduction |
|---|---|---|---|---|
| nothing | 277 | 0 | 20 | 0 |
| group environment | 109 | 168 | 18 | 2 |
| group material model | 117 | 160 | 16 | 4 |
| group mesh | 205 | 72 | 18 | 2 |
| group material textures | 277 | 0 | 18 | 2 |
| group material surface | 277 | 0 | 20 | 0 |
| every candidate axis | 43 | 234 | 10 | 10 |

The single axes that remove keys; every other candidate removes none in
either scene:

| axis | values seen, default | reduction, default | values seen, Bistro | reduction, Bistro |
|---|---|---|---|---|
| `USE_SHADOW_TINT` | 0 1 | 96 | 0 1 | 0 |
| `BXDF_MODEL` | 0 1 2 5 | 80 | 0 1 | 0 |
| `WORLD_SPACE_VERTICES` | 0 1 | 66 | 0 1 | 2 |
| `SOLID_WIREFRAME` | 0 1 | 48 | 0 | 0 |
| `LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED` | 0 1 | 24 | 0 1 | 1 |
| `USE_WIND` | 0 1 | 6 | 0 1 | 0 |
| `MATERIAL_BLENDING_MODE` | 0 | 0 | 0 1 6 | 4 |
| `USE_EMISSION_TEXTURE` | 0 | 0 | 0 1 | 1 |

### M1 classification by the interface rule of R2

Every material texture is a heap handle read from the material record
and every sampler and block of the standard shader is declared in every
variant (`program_interface.cpp`), so no candidate changes the declared
samplers, blocks or bindings. Varyings a candidate adds that derive from
attributes of the vertex format are declared by the generic shader from
the format (R2's varying rule).

| axis | group | class | reason |
|---|---|---|---|
| light counts (6) | environment | run-time | loop bounds from the light block counts (D4.7) |
| `LIGHT_SHADING_CLUSTERED` | environment | compile-time | the cluster buffers are declared in every variant; step 14 keeps it in the key with the three shadow axes below: their run-time forms multiply the generic shader's light and shadow code, and its pipeline builds took seconds ("M1 part two, environment group") |
| `SHADOW_FILTER` | environment | compile-time | tap pattern code over samplers of the layout; kept in the key by step 14 (see `LIGHT_SHADING_CLUSTERED`) |
| `SHADOW_BIAS` | environment | compile-time | normal offset drops `v_position_rounding`; kept in the key by step 14 (see `LIGHT_SHADING_CLUSTERED`) |
| `SHADOW_TECHNIQUE` | environment | compile-time | receiver side reads samplers of the layout; the caster side is the pass kind; kept in the key by step 14 (see `LIGHT_SHADING_CLUSTERED`) |
| `SHADOW_DEPTH_BITS` | environment | run-time | a constant of the bias math |
| `USE_SHADOW_TINT` | environment | run-time | the tint samplers are in the layout |
| `USE_DDGI` | environment | run-time | the DDGI samplers are in the layout |
| `USE_LIGHTMAP` | environment | run-time | atlas sampler in the layout; its varyings follow the `texcoord_2` attribute |
| `SOLID_WIREFRAME` | environment | compile-time | its varyings read `a_custom_4`, which no key axis named: run-time, its generic key shared one shader between the fill and the expanded fill formats and the wireframe draws lost their edges (step 14: 3221 pixels above 4/256, largest 222). The new compile-time `USE_WIREFRAME_STREAM` names the attribute; only the solid wireframe passes draw that format, so the axis removes no generic key |
| `BXDF_MODEL` | material model | run-time | a dispatch among functions; `FP16_PATHS` (compile-time, lit keys only) still splits unlit from lit where fp16 paths are on. Step 15: removes 80 startup keys of the default scene; its generic shaders' pipelines take about 30 % longer each ("M1 part two, material model group") |
| `MATERIAL_BLENDING_MODE` | material model | run-time within its alpha-tested class | output policy and discard are code; it selects the `*_ALPHA_TEST` pass gates (ID, PVS, depth-only: the varying set), `early_fragment_tests` of the overdraw variants and the color pass's discard, so the alpha-tested class stays compile-time in every pass (`ERHE_MATERIAL_ALPHA_TESTED_CLASS`). Step 15: removes 7 Bistro keys and merges generic shaders (fewer pipelines); the discard cost the generic shaders their early depth test, which step 15a's class in color keys gives back |
| `USE_CIRCULAR_BRUSHED_METAL`, its texgen mode | material model | compile-time | reads the tangent frame varyings, which the varying axes carry; kept in the key by step 15 with `SPECULAR_ANTI_ALIASING`: run-time they removed no startup key and raised the generic shaders' pipeline time ("M1 part two, material model group") |
| `SPECULAR_ANTI_ALIASING` | material model | run-time | its derivatives are taken in uniform control flow (R25), the mode being the pass's: class `environment` |
| `WORLD_SPACE_VERTICES` | mesh | run-time | the identity node transform path; R26 by D7 |
| `USE_WIND` | mesh | run-time | procedural displacement; the stream attributes are `USE_WIND_VERTEX_STREAM` (compile-time) |
| `USE_*_TEXTURE` (5) | material textures | run-time | heap fetches under a branch with gradients (D6) |
| texgen modes (5) | material textures | run-time | select a texcoord source; the tangent mode's varyings derive from the normal |
| `IDENTITY_TEXTURE_TRANSFORM` | material textures | run-time | arithmetic |
| `NORMAL_TEXTURE_ENCODING` | material textures | run-time | channel decoding arithmetic |
| detail blend axes (5) | material surface | run-time | material record and heap textures; node space reads a varying axis |
| `USE_LAYER_MATERIALS` | material surface | run-time | its weight attributes and varyings follow `USE_LAYER_WEIGHT_STREAM` (compile-time) |
| `USE_LAYER_HEIGHT_BLEND` | material surface | run-time | fetches already under a run-time branch with explicit gradients |
| `USE_LAYER_WETNESS` | material surface | run-time | vertex color alpha, a varying axis |
| `USE_MACRO_VARIATION` | material surface | run-time | noise of `v_position` |
| `FLAT_DRAW_COLOR` | none | compile-time | makes the key a position pass: drops the lit varyings and adds `v_flat_draw_index` |
| `OVERDRAW_WEIGHT` | none | compile-time | design D2.4 |

### Conversion group order

Largest key reduction first (default plus Bistro): environment (170),
material model (164), mesh (74), material textures (2), material surface
(0); implementation steps 14 - 18 in that order. No group is struck:
material surface removes no key in either scene, but material edits
(detail blend, layer materials, macro variation) change its axes (R10).

### M1 part two, environment group (implementation step 14)

The setup and command lines of step 3, adding `--path` and, for the generic
key counts, `--key-census --path generic_only`. Run-time: the six light
counts, `SHADOW_DEPTH_BITS`, `USE_SHADOW_TINT`, `USE_DDGI` and
`USE_LIGHTMAP`. Kept compile-time by the measurements below:
`LIGHT_SHADING_CLUSTERED`, `SHADOW_FILTER`, `SHADOW_TECHNIQUE`,
`SHADOW_BIAS` and `SOLID_WIREFRAME` (M1 classification above,
doc/erhe/shader_variants.md "Axis classes"). The new compile-time axis
`USE_WIREFRAME_STREAM`, and `bucket_primitives()` deriving a key against
the format it draws with, split 4 default scene keys that had shared a
variant across the fill and the expanded fill formats: 281 specialized keys
where step 3 counted 277.

| scene | specialized keys | generic keys (startup) |
|---|---|---|
| default | 281 | 135 |
| Bistro | 20 | 19 |

| scene | case | path | start s | drain s | render pipelines ms (count) | GPU ms viewport / shadows at rest |
|---|---|---|---|---|---|---|
| default | cold | specialized_only | 2.26 (2.25-2.33) | 2.30 (2.30-2.40) | 412 (25) | 0.885 / 0.355 |
| default | cold | generic_then_specialized | 2.07 (2.04-2.09) | 5.05 (4.91-5.17) | 428 (26) | 0.872 / 0.337 |
| default | warm | specialized_only | 0.94 (0.93-0.96) | 1.00 (0.99-1.00) | 16 (25) | 0.721 / 0.258 |
| default | warm | generic_then_specialized | 0.94 (0.93-0.95) | 1.12 (1.11-1.13) | 21 (30) | 0.723 / 0.234 |
| default | warm | generic_only | 0.95 (0.93-0.95) | 1.00 (1.00-1.00) | 20 (25) | 0.749 / 0.282 |
| Bistro | cold | specialized_only | 4.32 (4.29-4.47) | 4.31 (4.27-4.46) | 1026 (29) | 0.697 / 2.019 |
| Bistro | cold | generic_then_specialized | 5.05 (4.94-5.09) | 5.79 (5.70-5.84) | 2846 (40) | 0.726 / 1.802 |
| Bistro | warm | specialized_only | 2.47 (2.44-2.52) | 2.46 (2.43-2.51) | 38 (29) | 0.686 / 1.482 |
| Bistro | warm | generic_then_specialized | 2.49 (2.45-2.51) | 2.51 (2.47-2.54) | 81 (40) | 0.680 / 1.483 |
| Bistro | warm | generic_only | 2.49 (2.46-2.62) | 2.48 (2.45-2.61) | 40 (29) | 0.760 / 1.486 |

- Images (`shader_variant_verify.py --only-images`, Debug, validation on):
  147 of 147 checks; every render identical but `ddgi` (largest
  difference 1); every value of the 10 run-time axes drawn.
- R18: on `generic_then_specialized` the longest main loop tick between the
  start and the drain is 3.2 - 4.0 ms cold and 1.5 - 2.2 ms warm (default),
  3.0 - 3.3 ms cold (Bistro), against a rest median of 1.3 - 1.5 ms (the
  bench JSON's `after_start`).
- R19: `generic_only` at rest, the viewport's GPU time is 4 % (default) and
  11 % (Bistro) above `specialized_only`, the shadow passes' within the
  spread; the longest tick at rest is within 1 ms of `specialized_only`.
- The generic shader's pipeline builds decided the four axes kept in the
  key: with every environment axis run-time, Bistro's cold start was 16.4 s
  (one run), its first draw 13 s, its pipelines 14.0 s. One run each with
  one axis literal in the generic shader: `LIGHT_SHADING_CLUSTERED` 6.4 s of
  pipelines, `SHADOW_TECHNIQUE` 6.9 s, `SHADOW_FILTER` 7.6 s,
  `USE_SHADOW_TINT` 8.8 s, `SHADOW_BIAS` 11.1 s; the first four but the
  tint 2.6 s (start 4.74 s), all five 2.4 s (start 4.61 s). The four kept
  in the key remove no startup key in either scene; the tint removes 96
  default scene keys.
- With the shadow filter, technique and bias run-time, the terrain render
  differed in one pixel by 5/256 (12 pixels by 1 - 2) on shadow tie pixels
  along terrain creases; with them literal it was identical.

### Singleton generic keys (implementation step 14a)

The setup and command lines of step 14. On `generic_then_specialized` the
need walk builds the specialized variant of a generic key it asks for one
specialized key. Step 15a removed the rule: it gained nothing measurable
and took the stand-in from 37 default scene keys.

| scene | generic keys collected | of one specialized key | generic shaders at the drain |
|---|---|---|---|
| default | 135 | 37 | 98 |
| Bistro | 8 (library keys) | 7 | 12 |

| scene | case | path | start s | drain s | render pipelines ms (count) | SPIR-V compiles |
|---|---|---|---|---|---|---|
| default | cold | specialized_only | 2.32 (2.28-2.62) | 2.40 (2.30-2.71) | 413 (25) | 657 |
| default | cold | generic_then_specialized | 2.09 (2.03-2.13) | 5.07 (4.87-5.48) | 419 (25) | 381 |
| default | warm | specialized_only | 0.96 (0.96-0.98) | 1.00 (1.00-1.00) | 17 (25) | 0 |
| default | warm | generic_then_specialized | 0.96 (0.95-0.97) | 1.11 (1.10-1.12) | 17 (25) | 0 |
| Bistro | cold | specialized_only | 4.43 (4.38-4.56) | 4.42 (4.36-4.55) | 1063 (29) | 135 |
| Bistro | cold | generic_then_specialized | 4.95 (4.72-4.97) | 5.63 (5.39-5.66) | 2599 (40) | 159 |
| Bistro | warm | specialized_only | 2.46 (2.43-2.55) | 2.45 (2.42-2.53) | 38 (29) | 0 |
| Bistro | warm | generic_then_specialized | 2.50 (2.48-2.54) | 2.52 (2.50-2.57) | 86 (40) | 0 |

- Default scene: 37 generic shaders fewer, the cold start and the drain
  within the spread of step 14 (2.07 s and 5.05 s): the 37 specialized
  variants are built in the parallel pass in place of their generic
  shaders, and no pipeline is saved, since the walk's pipeline warmups
  make 25 either way.
- Bistro: the bench opens the scene by its startup script after the
  prewarm, so its scene keys are not in the need walk and resolve at
  their first draw, each on the generic path: 11 generic shaders and the
  40 render pipelines remain, and the cold start stays 0.5 s above
  `specialized_only`. The step's target (Bistro cold on
  `generic_then_specialized` no slower than `specialized_only`) is not
  met by a rule of the need walk alone.

### Need walk at scene open (implementation step 14b)

The setup and command lines of step 14. A scene opened after init gets a
walk of its own before its first draw (`doc/editor/prewarm.md` "Scene
walk"): the collect pass over the scene's enabled passes and filtered
meshes, and the parallel build, with every key specialized on
`generic_then_specialized`; no resolve pass, no pipeline warmup. The
default scene opens before the init walk and has no scene walk.

| scene | case | path | start s | drain s | render pipelines ms (count) | SPIR-V compiles |
|---|---|---|---|---|---|---|
| default | cold | specialized_only | 2.29 (2.25-2.44) | 2.30 (2.30-2.50) | 417 (25) | 657 |
| default | cold | generic_then_specialized | 2.10 (2.06-2.17) | 5.09 (4.85-5.44) | 415 (25) | 381 |
| default | warm | specialized_only | 0.96 (0.96-0.98) | 1.00 (0.99-1.00) | 17 (25) | 0 |
| default | warm | generic_then_specialized | 0.96 (0.95-0.97) | 1.12 (1.11-1.13) | 17 (25) | 0 |
| Bistro | cold | specialized_only | 4.26 (4.25-4.31) | 4.25 (4.23-4.30) | 1105 (29) | 223 |
| Bistro | cold | generic_then_specialized | 4.53 (4.32-4.59) | 4.52 (4.31-4.58) | 1252 (29) | 225 |
| Bistro | warm | specialized_only | 2.50 (2.43-2.54) | 2.49 (2.42-2.53) | 35 (29) | 0 |
| Bistro | warm | generic_then_specialized | 2.50 (2.46-2.55) | 2.49 (2.45-2.54) | 40 (29) | 0 |

- Bistro's walk collects 55 keys (its first draw compiled 11 in step 3)
  in about 25 ms and builds them in about 75 ms cold, 7 ms warm. The
  walk's frame has a main thread tick of about 190 ms cold and 170 ms
  warm, the load frame of R18; the longest render phase is the first
  draw, 1.0 - 1.2 s, mostly its 29 pipelines, made serially as before.
- Both paths now make the same 29 pipelines and no generic shader for
  Bistro's draws. Bistro cold varies more between bench invocations than
  within one, on both paths alike: three invocations of five cold runs
  each gave medians of 4.26, 4.56 and 4.51 s on `specialized_only` and
  4.53, 4.31 and 4.52 s on `generic_then_specialized`, the pipeline term
  moving with them (1.10 against 1.25 s). Bistro cold on
  `generic_then_specialized` is no slower than on `specialized_only`
  and 0.4 - 0.6 s faster than in step 14a (4.95 s); on
  `specialized_only` it stays within the spread of step 14a (4.43 s),
  since the walk costs about what the serial first-draw compiles of its
  11 keys did. Warm Bistro is 0.04 s above step 14a on `specialized_only`.
- Measured before the final rules, the walk with a resolve pass and the
  shadow pipeline warmups made 47 pipelines (18 that no draw used) and
  cost about 390 ms cold; generic shaders for the five generic keys of
  more than one key added 1.4 s of pipeline builds and 0.45 s to
  `generic_then_specialized`; the content library materials raised the
  walk to 205 keys; without the pass filters the collect pass took
  about 65 ms.

### M1 part two, material model group (implementation step 15)

The setup and command lines of step 14. Run-time, of class `primitive`:
`BXDF_MODEL` and `MATERIAL_BLENDING_MODE`, read from the primitive record
(doc/erhe/shader_variants.md "Primitive words"). Kept compile-time by the
measurements below: `USE_CIRCULAR_BRUSHED_METAL`, its texgen mode and
`SPECULAR_ANTI_ALIASING` (M1 classification above).

| scene | specialized keys | generic keys (startup, `generic_only`) |
|---|---|---|
| default | 281 | 103 (step 14: 135) |
| Bistro | 64 (with the scene walk of step 14b) | 53 (both axes literal: 5 more, by the SPIR-V compiles) |

Per axis, the startup keys a run-time axis removes (the census of step 14's
setup) and one invocation of three cold runs per configuration:
the default scene on `generic_then_specialized`, and Bistro on
`generic_only`, where every draw is on a generic shader (on
`generic_then_specialized` the scene walk builds Bistro's keys specialized).

| run-time axes | keys removed, default / Bistro | default start s | default SPIR-V compiles | Bistro start s | Bistro pipelines ms (count) | Bistro GPU ms viewport |
|---|---|---|---|---|---|---|
| none (step 14b) | 0 / 0 | 2.07 | 381 | 4.96 | 1697 (29) | 0.83 |
| `BXDF_MODEL` | 80 / 0 | 2.03 | 317 | 5.53 | 2222 (29) | 0.96 |
| `MATERIAL_BLENDING_MODE` | 0 / 7 | 2.08 | 381 | 4.62 | 1378 (26) | 1.37 |
| both | 80 / 7 | 2.05 | 317 | 5.12 | 1808 (26) | 1.61 |
| both, brushed metal and its texgen mode, specular anti-aliasing | 80 / 7 | 2.03 | 317 | 5.33 | 2022 (26) | 1.66 |

| scene | case | path | start s | drain s | render pipelines ms (count) | SPIR-V compiles | GPU ms viewport / shadows at rest |
|---|---|---|---|---|---|---|---|
| default | cold | specialized_only | 2.33 (2.28-2.43) | 2.40 (2.30-2.50) | 405 (25) | 657 | 0.791 / 0.311 |
| default | cold | generic_then_specialized | 2.06 (2.03-2.10) | 5.17 (4.97-5.66) | 421 (25) | 317 | 0.793 / 0.292 |
| default | warm | specialized_only | 0.97 (0.95-0.98) | 1.00 (1.00-1.00) | 16 (25) | 0 | 0.728 / 0.210 |
| default | warm | generic_then_specialized | 0.95 (0.95-0.97) | 1.12 (1.11-1.13) | 17 (25) | 0 | 0.730 / 0.201 |
| default | warm | generic_only | 0.95 (0.95-0.98) | 1.00 (1.00-1.00) | 22 (25) | 0 | 0.843 / 0.211 |
| Bistro | cold | specialized_only | 4.52 (4.32-4.56) | 4.50 (4.31-4.54) | 1253 (29) | 223 | 0.795 / 1.944 |
| Bistro | cold | generic_then_specialized | 4.54 (4.50-4.56) | 4.53 (4.49-4.55) | 1270 (29) | 225 | 0.739 / 1.827 |
| Bistro | warm | specialized_only | 2.54 (2.51-2.56) | 2.53 (2.50-2.55) | 42 (29) | 0 | 0.678 / 1.474 |
| Bistro | warm | generic_then_specialized | 2.52 (2.51-2.54) | 2.51 (2.49-2.53) | 42 (29) | 0 | 0.685 / 1.477 |
| Bistro | warm | generic_only | 2.50 (2.47-2.54) | 2.49 (2.46-2.52) | 37 (26) | 0 | 1.363 / 1.489 |

- `BXDF_MODEL` removes 80 default scene keys: 64 SPIR-V compiles fewer at
  the cold start on `generic_then_specialized` (381 to 317), the start 2.10
  to 2.06 s. Its generic shaders compile every model the varyings allow, and
  their pipelines take about 30 % longer each (Bistro on `generic_only`: 77
  against 58 ms); it stays run-time, since on the default path the scene
  walk keeps Bistro off the generic shaders and the default scene's
  pipelines do not change (421 against 415 ms).
- `MATERIAL_BLENDING_MODE` removes no default scene key and 7 of Bistro's,
  and merges generic shaders (Bistro: 29 to 26 pipelines, 1697 to 1378 ms
  on `generic_only`). Its discard in every generic shader of a color key
  costs the early depth test: Bistro's viewport on `generic_only` takes 1.36
  ms of GPU time against 0.68 ms on `specialized_only` (R19 holds: the
  longest tick at rest is 3.5 ms against 2.9 ms, the rest median 2.0 against
  1.3 ms).
- The brushed metal block with its texgen selection and every specular
  anti-aliasing mode in every generic shader removed no startup key in
  either scene and raised Bistro's generic pipelines from 1808 to 2022 ms:
  both stay compile-time, their uses keeping the two forms.
- Bistro cold on `specialized_only` (4.52 s) is within the invocation
  spread step 14b measured (4.26, 4.56 and 4.51 s), its pipeline term moving
  with it (1.25 s); `generic_then_specialized` matches it (4.54 s).
- Images (`shader_variant_verify.py --only-images`, Debug, validation on):
  170 of 170 checks, every render identical but `ddgi` (largest difference
  1); every value of the 12 run-time axes drawn, and every brushed metal
  texgen mode rendered (a material edit per mode).
- R18: on `generic_then_specialized` the longest main loop tick between
  the start and the drain is 3.0 - 3.5 ms cold and 1.6 - 2.5 ms warm
  (default scene), against a rest median of 1.3 - 1.4 ms; Bistro has no
  frame between its start and its drain.

### Review 2 fixes (implementation step 15a)

The setup and command lines of step 14. The init walk requests every
generic key generic again (the singleton rule of step 14a is removed), and
the alpha-tested class of `MATERIAL_BLENDING_MODE` is compile-time in the
color keys too: only the generic shaders of alpha-tested keys discard.

| scene | case | path | start s | drain s | render pipelines ms (count) | SPIR-V compiles | GPU ms viewport / shadows at rest |
|---|---|---|---|---|---|---|---|
| default | cold | specialized_only | 2.32 (2.29-2.33) | 2.40 (2.30-2.40) | 418 (25) | 657 | 0.795 / 0.290 |
| default | cold | generic_then_specialized | 2.03 (2.00-2.05) | 5.95 (5.16-6.10) | 430 (26) | 317 | 0.793 / 0.299 |
| default | warm | specialized_only | 0.98 (0.96-0.98) | 1.00 (0.99-1.00) | 17 (25) | 0 | 0.729 / 0.183 |
| default | warm | generic_only | 0.95 (0.94-0.97) | 1.00 (0.99-1.00) | 22 (25) | 0 | 0.797 / 0.220 |
| Bistro | cold | specialized_only | 4.50 (4.40-4.59) | 4.49 (4.39-4.57) | 1237 (29) | 223 | 0.789 / 1.940 |
| Bistro | cold | generic_then_specialized | 4.60 (4.49-4.65) | 4.58 (4.48-4.63) | 1244 (29) | 239 | 0.801 / 1.959 |
| Bistro | warm | specialized_only | 2.50 (2.48-2.52) | 2.49 (2.47-2.51) | 36 (29) | 0 | 0.673 / 1.477 |
| Bistro | warm | generic_only | 2.50 (2.47-2.56) | 2.49 (2.46-2.54) | 50 (29) | 0 | 0.823 / 1.481 |

- The default scene's cold start on `generic_then_specialized` is 2.03 s
  against 2.06 s in step 15: neither the 37 keys that draw their generic
  shader again nor the class split in the color keys makes it slower. Its
  drain is 0.8 s later (5.95 against 5.17 s), the 37 keys' specialized
  variants now being background builds.
- `generic_only` at rest: the viewport's GPU time drops from 1.363 to
  0.823 ms in Bistro (1.22 times `specialized_only`; step 15: 2.0 times)
  and from 0.843 to 0.797 ms in the default scene (1.09 times); the shadow
  passes stay within the spread. Bistro on `generic_only` has 29
  pipelines again (step 15: 26), the class splitting the generic shaders
  its alpha-tested and opaque materials shared.
- Bistro cold, `generic_then_specialized` against `specialized_only`:
  4.60 against 4.50 s, overlapping spreads, its scene walk building every
  key specialized on both paths (step 15: 4.54 against 4.52 s).
- Images (`shader_variant_verify.py --only-images`, Debug, validation on):
  every render within 4/256 (largest difference 1, `ddgi`), the id pass of
  the materials scene identical on both paths, generic tint casters of the
  blended, screen-door and alpha-test modes in the shadow tint render, and
  every value of the 12 run-time axes drawn through a generic shader, now
  counted from the entries each `generic_only` render stamps.

### Drift attribution (implementation step 15b)

The setup of step 3, path `specialized_only`, editors of the step 3b commit
(570afdfce), step 14a (d2c323401), step 14b (f25a2ffb1) and HEAD (step
15a), each run with its own `res/`, `config/` and bench script. One run per
case and editor in turn, five rounds, so the machine's drift reaches every
editor alike; a cell is the median start in seconds with the range, and the
summed render pipeline time.

Round A, step 3b against HEAD before the fix:

| scene | case | 3b | HEAD |
|---|---|---|---|
| default | cold | 2.31 (2.24-2.58) | 2.30 (2.30-2.32) |
| default | warm | 0.96 (0.95-0.96) | 0.98 (0.97-0.98) |
| Bistro | cold | 4.35 (4.34-4.41), 1035 ms | 4.54 (4.52-4.59), 1258 ms |
| Bistro | warm | 2.50 (2.47-2.54) | 2.56 (2.53-2.60) |

Round B, Bistro, the bisection:

| case | 3b | 14a | 14b | HEAD |
|---|---|---|---|---|
| cold | 4.46 (4.30-4.49), 1093 ms | 4.44 (4.32-4.57), 1073 ms | 4.48 (4.29-4.49), 1243 ms | 4.53 (4.33-4.54), 1250 ms |
| warm | 2.49 (2.45-2.51) | 2.48 (2.46-2.52) | 2.54 (2.53-2.59) | 2.54 (2.51-2.57) |

Rounds C and D, with the fix (D also with the experiment below):

| scene | case | 3b | 14b | HEAD with the fix | serial scene walk |
|---|---|---|---|---|---|
| Bistro | cold (C) | 4.39 (4.35-4.58), 1036 ms | 4.56 (4.47-4.64), 1275 ms | 4.47 (4.40-4.51), 1251 ms | |
| Bistro | warm (C) | 2.51 (2.42-2.53) | 2.56 (2.49-2.57) | 2.55 (2.53-2.56) | |
| Bistro | cold (D) | 4.47 (4.30-4.50), 1092 ms | | 4.42 (4.30-4.49), 1222 ms | 4.70 (4.55-4.80), 1132 ms |
| Bistro | warm (D) | 2.49 (2.49-2.52) | | 2.54 (2.48-2.56) | 2.51 (2.49-2.57) |
| default | cold (C) | 2.31 (2.28-2.34) | 2.29 (2.26-2.50) | 2.32 (2.30-2.43) | |
| default | warm (C) | 0.95 (0.95-0.97) | 0.98 (0.97-0.99) | 0.98 (0.98-1.01) | |

- The earlier medians (Bistro warm 2.38 s after step 3b, 2.54 s after step
  15) came from separate invocations: interleaved, step 3b starts Bistro
  warm in 2.49 - 2.51 s, and the drift is 0.05 s warm and 0.1 - 0.2 s cold.
  The default scene's cold start does not drift; its warm start is 0.02 -
  0.03 s later from step 14b on (render pipelines from the pipeline cache:
  26 against 12 ms), outside this step.
- The cause is the scene walk of step 14b; step 14a equals step 3b. Up to
  the scene's homed tools the phases agree within 0.03 s; the walk then took 120 -
  140 ms cold (collect 40 - 47 ms, build 80 - 94 ms) and 42 - 48 ms warm
  (collect 34 - 39 ms), and the first draw's 16 pipelines took about 0.2 s
  longer than in step 3b.
- Of the walk's 55 keys, 11 were drawn (held by the draw lists, the 11 keys
  step 3b compiled at the first draw). 34 of the other 44 were the fixed
  draw-list occluder set of `Shadow_renderer::prewarm_pipelines()`, every
  shadow technique for every caster vertex format and both position
  encodings, which the scene walk requested beside the init walk; the
  others are the color keys without `USE_SHADOW_TINT` (5), the bucket
  path's depth-only caster keys (3) and the distance technique's tint
  keys (2).
- The fix: a scene walk requests the occluder keys of the scene's meshes
  alone (`Shadow_occluder_keys::given_meshes`, `make_shadow_occluder_key()`,
  the key the draw lists derive); the init walk keeps every format. Bistro's
  walk collects 22 keys (11 drawn, no compile at the first draw), 157
  SPIR-V compiles against 223, and takes 67 - 98 ms cold (collect 25 - 45
  ms, build 42 - 53 ms) and 30 - 39 ms warm. Bistro cold is back within
  step 3b's spread (rounds C and D).
- The first draw's pipelines stay 0.1 - 0.2 s above step 3b. With the walk
  building its keys serially (round D, an experiment, not kept) they take
  1132 ms against 1222 ms after the parallel build: the all-core burst just
  before the first draw slows the serial pipeline builds that follow, while
  the serial build costs 0.3 s more. Step 20b, which builds those pipelines
  in parallel, takes this term.
- Warm Bistro keeps 0.03 - 0.05 s: the walk's collect pass, serial on the
  main thread, and its build (4 - 6 ms).

### Parallel first-draw pipelines (implementation step 20b)

The setup and command lines of step 3, editors of the step 15b commit
(ebb68e937, "before") and of step 20b ("after"), each run with its own
`res/`, `config/` and bench script, interleaved as in step 15b: one run
per scene, path, case and editor in turn, five rounds, the editor order
alternating per round. A draw-list draw creates the pipelines it misses
together on the foreground executor (`doc/erhe/draw_list_renderer.md`
"First-draw pipelines"); the need walk creates none (design D12.6). A
cell is the median with the range; the first-draw render phase is the
longest render phase up to the drain (median), the render pipeline time is
summed over threads.

| scene | case | path | start s before | start s after | first-draw render ms before / after | render pipelines ms (count) before / after |
|---|---|---|---|---|---|---|
| default | cold | specialized_only | 2.29 (2.26-2.37) | 2.22 (2.20-2.34) | 336 / 248 | 417 / 424 (25) |
| default | cold | generic_then_specialized | 2.04 (1.99-2.08) | 1.95 (1.93-1.98) | 333 / 250 | 431 / 448 (26) |
| default | warm | specialized_only | 0.98 (0.97-0.99) | 0.98 (0.95-0.99) | 36 / 37 | 26 / 28 (25) |
| default | warm | generic_then_specialized | 0.96 (0.95-0.99) | 0.97 (0.95-0.97) | 36 / 37 | 31 / 33 (30) |
| Bistro | cold | specialized_only | 4.37 (4.19-4.59) | 4.12 (3.94-4.28) | 1106 / 835 | 1189 / 1398 (29) |
| Bistro | cold | generic_then_specialized | 4.50 (4.32-4.70) | 4.15 (4.09-4.17) | 1180 / 833 | 1263 / 1399 (29) |
| Bistro | warm | specialized_only | 2.54 (2.50-2.55) | 2.52 (2.48-2.54) | 81 / 69 | 53 / 56 (29) |
| Bistro | warm | generic_then_specialized | 2.52 (2.50-2.54) | 2.53 (2.50-2.56) | 76 / 68 | 54 / 56 (29) |

- Bistro cold starts 0.25 - 0.35 s sooner and its first-draw render phase
  drops from 1.1 - 1.2 s to 0.83 s; the default scene cold starts 0.07 -
  0.09 s sooner, its first-draw render phase 336 to 248 ms. Warm starts do
  not change. The drains do not change.
- The pipelines are the draws' own: the same counts before and after, and
  each batch holds only variants its draw then binds. The summed pipeline
  time rises by 0.1 - 0.2 s (parallel creations share the cores), the wall
  time falls.
- Bistro's first draw makes seven batches, serial one after another: four
  shadow draws (1, 2, 1 and 2 pipelines, 15 - 28 ms each) and three color
  draws of the `Polygon Fill` base pipeline (3, 1 and 1 pipelines, 160 -
  190 ms each); its occlusion test, sky, grid and overlay copy pipelines
  (about 75 ms) and the default scene's post processing pipelines are made
  one at a time by their renderers. The default scene's first draw makes
  two batches (1 shadow, 2 color). One batch over every draw of the frame
  would take about the longest pipeline, 0.2 s in Bistro against 0.6 s
  now; it needs the passes to give their draw parameters before the frame
  draws.
- The default scene's warm start reads its 25 pipelines from the pipeline
  cache in 26 - 28 ms as in step 15b: the two color pipelines of its draw
  batch are a small part of it.
- R19: on the default scene the longest main loop tick between the start
  and the drain is 1.3 - 1.5 ms on `specialized_only` and 2.0 - 3.0 ms on
  `generic_then_specialized`, the same as before; Bistro has no frame
  between its start and its drain.

### Background compute programs (implementation step 20c)

The setup and command lines of step 3, editors of the step 20b commit
(68f134ac0, "before") and of step 20c ("after"), each run with its own
`res/`, `config/` and bench script, interleaved as in step 15b (five
rounds, the editor order alternating per round). `Ray_trace_renderer`,
`Ddgi_renderer`, `Radiance_cascades_renderer` and `Lightmap_baker` build
their programs on the background executor, and a first use waits for them
(`doc/editor/prewarm.md` "Background renderer programs"); the init batch
keeps the programs of `Gpu_cull_classifier`, `Overdraw_counter`,
`Light_cluster_gpu_binner` and `Sky_renderer`. A cell is the median with
the range; the longest tick is the longest main loop tick from the start to
the drain (median of the runs); the compute pipeline time is summed over
threads up to the start (the scene's end of session on Bistro); the
background builds' end is the time of each batch's `builds done` line from
the first log line, in the order ray trace, DDGI, radiance cascades,
lightmap.

| scene | case | path | start s before | start s after | longest tick ms before / after | compute pipelines ms (count) before / after | background builds done s after |
|---|---|---|---|---|---|---|---|
| default | cold | specialized_only | 2.23 (2.15-2.32) | 2.10 (2.09-2.32) | 1.8 / 1.7 | 2678 / 1877 (33) | 0.75, 0.81, 0.91, 0.96 |
| default | cold | generic_then_specialized | 1.96 (1.95-1.98) | 1.87 (1.84-1.93) | 3.2 / 3.0 | 2676 / 1892 (33) | 0.73, 0.80, 0.87, 0.97 |
| default | warm | specialized_only | 0.99 (0.96-0.99) | 0.96 (0.94-0.96) | 1.3 / 1.4 | 49 / 35 (33) | 0.22 - 0.23 |
| default | warm | generic_then_specialized | 0.96 (0.94-0.96) | 0.94 (0.92-0.95) | 2.1 / 1.8 | 49 / 32 (33) | 0.23 |
| Bistro | cold | specialized_only | 4.01 (3.95-4.22) | 3.99 (3.91-4.26) | - | 2674 / 1923 (33) | 0.73, 0.81, 0.92, 0.95 |
| Bistro | cold | generic_then_specialized | 4.13 (4.11-4.25) | 4.10 (4.08-4.13) | - | 2656 / 1898 (33) | 0.73, 0.81, 0.92, 0.95 |
| Bistro | warm | specialized_only | 2.54 (2.52-2.56) | 2.51 (2.50-2.55) | - | 51 / 34 (33) | 0.23 |
| Bistro | warm | generic_then_specialized | 2.52 (2.51-2.56) | 2.50 (2.48-2.53) | - | 58 / 34 (33) | 0.22 - 0.23 |

- The init batch takes 0.14 s cold against 0.27 - 0.28 s before, most of
  it the `cull_classify` pipeline (about 125 ms), which the first frame's
  GPU culling classification uses. The default scene cold starts 0.09 -
  0.13 s sooner, the warm starts 0.02 - 0.03 s sooner. On Bistro the
  init ends 0.1 s sooner cold (frame 12 of the startup script at 1.45 s
  against 1.54 - 1.57 s), but the scene's load and first draw vary by 0.2 s
  between runs of either editor (a first-draw render phase of 710 or 860
  ms), so the start does not change within the spread.
- The four batches start at the renderers' construction and are done
  0.7 - 1.0 s after the first log line cold (0.22 - 0.23 s warm), before
  the main loop, and no run joined one. The time they take no
  longer adds to init, while their builds share the cores with the rest of
  init; their summed compute pipeline time falls from about 2.7 s to 1.9 s.
- The earlier estimate of 0.4 - 0.5 s took the 2.6 s of compute pipelines
  summed over threads; their wall time in the init batch was 0.27 - 0.28
  s, which bounds what this step removes from init.
- R19: the longest main loop tick from the start to the drain is 1.4 -
  3.0 ms, the same as before.

### One pipeline batch per frame (implementation step 20d)

The setup and command lines of step 3, editors of the step 20c commit
(ec5064fe6, "before") and of step 20d ("after"), interleaved as in step
15b (five rounds, the editor order alternating per round). The frame's
draws hand their pipelines to one batch before the frame draws
(`doc/erhe/draw_list_renderer.md` "One pipeline batch per frame"); on
`specialized_only` the content library and preview keys build in the
background after the init walk (`doc/editor/prewarm.md` "Library walk").
A cell is the median with the range; first-draw render phase and render
pipeline time as in step 20b; the batches are those up to the drain (D: of
a draw, F: of a frame).

| scene | case | path | start s before | start s after | first-draw render ms before / after | render pipelines ms (count) before / after | batches before / after |
|---|---|---|---|---|---|---|---|
| default | cold | specialized_only | 2.12 (2.08-2.13) | 1.70 (1.68-1.72) | 252 / 203 | 403 / 461 (20) | 1D, 2D / 1F, 5F |
| default | cold | generic_then_specialized | 1.88 (1.84-1.98) | 1.79 (1.78-1.82) | 256 / 191 | 434 / 458 (21) | 1D, 2D / 1F, 5F |
| default | warm | specialized_only | 0.96 (0.95-0.98) | 0.92 (0.91-0.94) | 37 / 37 | 16 / 21 (20) | 1D, 2D / 1F, 5F |
| default | warm | generic_then_specialized | 0.94 (0.93-0.96) | 0.94 (0.92-0.95) | 37 / 37 | 22 / 26 (25) | 1D, 2D / 1F, 5F |
| Bistro | cold | specialized_only | 3.88 (3.80-4.17) | 3.51 (3.38-3.65) | 731 / 311 | 1205 / 1723 (24) | 1D, 2D, 1D, 2D, 3D, 1D, 1D / 14F |
| Bistro | cold | generic_then_specialized | 4.02 (3.92-4.14) | 3.59 (3.55-3.61) | 829 / 324 | 1379 / 1766 (24) | 1D, 2D, 1D, 2D, 3D, 1D, 1D / 14F |
| Bistro | warm | specialized_only | 2.52 (2.48-2.54) | 2.47 (2.43-2.50) | 70 / 50 | 46 / 101 (24) | as cold |
| Bistro | warm | generic_then_specialized | 2.51 (2.45-2.59) | 2.50 (2.49-2.53) | 71 / 51 | 46 / 101 (24) | as cold |

- Bistro's first draw makes one batch of 14 pipelines (the shadow and
  color draws, the occlusion test, sky and grid) in about 230 ms, the
  longest `Polygon Fill` pipeline, against seven draw batches and four
  renderer pipelines one after another; its first-draw render phase falls
  from 0.73 - 0.83 s to 0.31 - 0.32 s and its cold start by 0.37 - 0.43
  s. Only the overlay copy (about 8 ms) is made outside the batch.
- The default scene's first frame batches the one shadow pipeline its
  shadow node draws; the second frame, the first with the viewport's
  scene, batches the two color pipelines, the occlusion test, sky and grid
  in about 115 ms. Its seven post processing pipelines and the overlay copy
  (about 65 ms) stay with their renderers, which draw no scene.
- The pipeline counts are those of the step 20c editor in every cell: the
  batch requests the draws' own variants, one request per variant
  (`Base_render_pipeline::get_variant_key()`).
- The library walk makes most of the default scene's gain: with the frame
  batch alone (a first interleaved run of the same kind) its cold
  `specialized_only` start was 2.03 s, against 1.70 s with both (its 228
  library keys build in the background in 1.3 - 1.8 s and the first frames
  do not wait for them); Bistro's was 3.62 s, against 3.51 s. Measured with the library keys left out of the init walk
  entirely, the generic path would gain 0.11 s too, but building them in
  the background, specialized or generic, competed with the first frame's
  pipeline batch and started the default scene at 1.94 - 2.08 s against
  1.75 - 1.79 s; the generic path keeps them in the init walk.
- The summed pipeline time rises (parallel creations share the cores),
  warm too (Bistro 46 to 101 ms summed), while the warm first-draw render
  phase falls (70 to 50 ms) or stays.
- R19: the longest main loop tick from the start to the drain is 1.4 - 1.5
  ms on `specialized_only` and 1.8 - 3.2 ms on
  `generic_then_specialized`, the same as before; the requests walk no
  lists in a frame that changes nothing.
- The default scene's warm start reads its pipelines from the pipeline
  cache in 16 - 26 ms against 8 ms at step 3b. A bisect puts the rise at
  step 5 (630a6405c, the axis classes and their `ERHE_HAS_` / `ERHE_IS_` /
  `ERHE_VALUE_` defines), not at step 14b: every pipeline and stage is a
  pipeline cache hit (`VkPipelineCreationFeedback`), and the time is in the
  standard shader pipelines (`Shadow Renderer Cull Back` 7.8 ms, its depth
  clamp twin 2.2 ms, the two `Polygon Fill` 5.5 and 3.7 ms, against 0.1 -
  0.5 ms at step 3b). Built without the SPIR-V debug information (which
  embeds the preprocessed source with its defines) the total is 19 ms
  against 26 ms; the rest of the rise is not attributed. Ruling
  (orchestrator, 2026-12-27, for the user's review): not fixed; the
  options are no debug info in Release builds or only the defines a shader
  uses.

### Concurrency and default path (implementation step 19)

The setup and command lines of step 3, the step 19 editor; the bench's
`--build-count`, `--switch-limit` and `--background-threads` set
`threading.shader_variant_build_count`, `shader_variant_switch_limit` and
`background_thread_count` in the run's settings. One run per
configuration in turn, the order reversed every round (three rounds for
the sweeps, five for the path comparison); a cell is the median with the
range. The pace rule was off in every run: no frame measure is built, so
every frame passed `within_budget`. Longest tick: the longest main loop tick
from the start to the drain of the queue; the R18 reference is the rest
median of 1.4 ms (budget 11.4 ms).

Sweep, default scene, cold, `generic_then_specialized`, four background
workers, draw lists on (start s / drain s / longest tick ms):

| build count | switch 1 | switch 2 | switch 4 | switch 8 | switch 16 | switch 64 |
|---|---|---|---|---|---|---|
| 1 | 2.07 / 9.22 / 3.0 | 1.77 / 8.71 / 2.8 | 1.78 / 8.72 / 3.0 | 1.78 / 8.64 / 2.6 | 1.78 / 8.54 / 2.8 | 1.77 / 8.88 / 2.8 |
| 2 | 2.07 / 5.43 / 2.7 | 1.80 / 5.58 / 2.7 | 1.79 / 5.15 / 2.7 | 1.81 / 5.79 / 2.7 | 1.79 / 5.21 / 2.8 | 1.82 / 5.85 / 2.5 |
| 3 | 2.14 / 5.47 / 3.1 | 1.85 / 5.67 / 3.0 | 1.78 / 5.21 / 2.7 | 1.83 / 5.68 / 2.8 | 1.81 / 5.15 / 2.6 | 1.80 / 5.76 / 2.7 |
| 4 | 2.13 / 5.44 / 3.0 | 1.79 / 5.73 / 3.1 | 1.79 / 5.12 / 2.8 | 1.78 / 5.58 / 2.7 | 1.79 / 5.20 / 2.9 | 1.77 / 5.15 / 2.9 |

Wider background executor, switch limit 16 (build count 0: one per worker):

| background workers | build count | start s | drain s | longest tick ms | first-draw render ms |
|---|---|---|---|---|---|
| 4 | 4 | 1.79 (1.77-1.83) | 5.14 (5.02-5.63) | 2.7 | 192 |
| 8 | 4 | 1.81 (1.80-1.85) | 3.63 (3.58-4.18) | 2.8 | 192 |
| 8 | 6 | 1.78 (1.76-1.83) | 3.04 (3.03-3.08) | 3.1 | 192 |
| 8 | 8 (0) | 1.81 - 1.84 | 3.00 - 3.06 | 2.8 | 189 - 199 |
| 12 | 0 | 1.85 (1.84-1.92) | 2.65 (2.62-2.71) | 2.7 | 213 |
| 16 | 0 | 1.86 (1.85-1.88) | 2.44 (2.44-2.44) | 3.2 | 215 |
| 24 | 0 | 1.87 (1.87-1.88) | 2.27 (2.27-2.29) | 4.6 | 227 |

`--edit` (longest tick ms of the material edit / preset change / shader
edit windows), start s:

| scene | path | settings | start s | edit longest ticks ms |
|---|---|---|---|---|
| default | generic_then_specialized | 4 workers, 2 builds, switch 8 | 1.80 (1.76-1.82) | 329 / 420 / 1633 |
| default | generic_then_specialized | 8 workers, 8 builds, switch 64 | 1.86 (1.84-1.87) | 329 / 422 / 1684 |
| default | specialized_only | 4 workers | 1.70 (1.70-1.71) | 48 / 139 / 3320 |
| default | specialized_only | 8 workers | 1.76 (1.73-1.77) | 49 / 139 / 3268 |
| Bistro | generic_then_specialized | 4 workers, 2 builds, switch 8 | 3.67 (3.41-3.95) | 372 / 584 / 640 |
| Bistro | generic_then_specialized | 8 workers, 8 builds, switch 64 | 3.58 (3.55-3.59) | 375 / 588 / 679 |
| Bistro | specialized_only | 4 workers | 3.56 (3.44-3.57) | 60 / 326 / 635 |
| Bistro | specialized_only | 8 workers | 3.53 (3.53-3.55) | 59 / 324 / 580 |

With the bucket path (draw lists off), default scene cold on
`generic_then_specialized`: 4 workers, 2 builds, switch 8 start 2.48 s,
drain 5.80 s, longest tick 3.3 ms; 8 workers, 8 builds, switch 64 start
2.04 s, drain 3.33 s, longest tick 3.5 ms.

- R18 holds with the pace rule off at every build count and switch limit
  (longest tick 2.2 - 4.7 ms), on both renderers: the rule and its frame
  measure are removed (design D21.5). The defaults are the largest values
  swept: one build per background worker and a switch limit of 64.
- A switch limit of 1 starts 0.3 s later: the frame of the first draw
  takes about 0.4 s against 0.19 s. No other switch limit changes the
  start or the drain beyond the spread.
- The drain stops falling above two builds. The two statistics jobs of
  `shader_session_programs` (`shader_analytics.max_jobs` 2, busy until 16
  - 28 s cold) hold two of the four background workers; with eight workers
  the drain falls to 3.0 s, with 24 to 2.3 s, but every width above four
  starts the default scene later (1.84 - 1.87 s against 1.78 - 1.80 s; on
  `specialized_only` 1.76 against 1.70 s, through the library walk's wider
  batch), so the background executor keeps four workers. Open for the
  user's decision: the statistics jobs at a lower priority, or one job.
- The edit frames do not depend on the build count or the switch limit.
  They exceed R18 on both paths: a material edit's frame takes 329 ms on
  `generic_then_specialized` (the generic shader of the new key and its
  pipelines, synchronously) against 48 ms on `specialized_only`, a preset
  change 420 against 139 ms, a shader edit 1.6 - 3.3 s (step 19a).

Default path, the step 19 defaults (four background workers, one build per
worker, switch limit 64), five rounds, against the step 3b baseline
(`specialized_only`; the step 3b record, and in parentheses the step 3b
editor run interleaved in step 15b):

| scene | case | path | start s | drain s | step 3b start s | step 3b drain s | longest tick ms | SPIR-V compiles (ms) | render pipelines (ms) |
|---|---|---|---|---|---|---|---|---|---|
| default | cold | specialized_only | 1.67 (1.67-1.72) | 1.70 (1.70-1.80) | 2.30 (2.31) | 2.40 | 1.4 | 294 (3197) | 20 (450) |
| default | cold | generic_then_specialized | 1.78 (1.77-1.82) | 5.03 (4.89-5.68) | | | 3.7 | 331 (4776) | 21 (469) |
| default | warm | specialized_only | 0.91 (0.90-0.94) | 1.00 (1.00-1.00) | 0.92 (0.95) | 1.00 | 1.5 | 0 | 20 (21) |
| default | warm | generic_then_specialized | 0.93 (0.91-0.94) | 1.02 (1.00-1.04) | | | 1.7 | 0 | 25 (28) |
| Bistro | cold | specialized_only | 3.44 (3.32-3.58) | 3.43 (3.30-3.57) | 4.23 (4.35 - 4.47) | 4.22 | - | 157 (1595) | 24 (1512) |
| Bistro | cold | generic_then_specialized | 3.62 (3.55-3.73) | 3.60 (3.54-3.72) | | | - | 173 (1960) | 24 (1785) |
| Bistro | warm | specialized_only | 2.46 (2.40-2.51) | 2.44 (2.39-2.50) | 2.38 (2.49 - 2.51) | 2.37 | - | 0 | 24 (107) |
| Bistro | warm | generic_then_specialized | 2.46 (2.44-2.52) | 2.45 (2.43-2.50) | | | - | 0 | 24 (110) |

- `generic_then_specialized` is not faster than `specialized_only` in any
  case: 0.11 s later cold on the default scene, 0.18 s later cold on
  Bistro, equal warm. The default path stays `specialized_only` (design
  D15.2).
- The generic path builds every specialized key either way: the default
  scene's 281 specialized variants plus 103 generic shaders (the
  specialized ones in the background, done at 5.0 s), Bistro's 31
  specialized variants plus 8 generic shaders. In Bistro the scene walk
  builds the scene's keys specialized before its first draw (R10), so the
  generic shaders are only those of the init walk's library and preview
  keys, built in addition. Bistro's cold start is mostly the scene load and
  its 24 pipelines (1.5 - 1.8 s summed), not the shaders.
- Against step 3b, `specialized_only` starts the default scene 0.63 s
  sooner cold (2.30 to 1.67 s) and its drain ends 0.70 s sooner (2.40 to
  1.70 s); Bistro cold 0.8 - 1.0 s sooner (4.23 - 4.47 to 3.44 s). Warm
  starts are within the drift of step 15b (default 0.91 against 0.92 -
  0.95 s, Bistro 2.46 against 2.38 - 2.51 s).

### Edit stalls (implementation step 19a)

The setup and command lines of step 3, the step 19 editor (ef593586e), cold,
three runs per path and scene, `--edit --edits
material,preset,texture,light,cluster`. Each edit waits for the drain before
it; a cell is the median (range) of the longest main loop tick of the 60
frames from the edit, and every long tick is the render thread's. Builds are
those the log records in the window (on `generic_then_specialized` the
specialized ones are background builds); pipelines are the frame batches. The
R18 reference is the rest median tick (1.4 - 1.6 ms): budget 11.4 - 11.6 ms.
The edits:

- material: a material set unlit (the first whose key changes: Titanium,
  Vespa_Headlight.001);
- preset: the shadow filter `pcf_4x4` to `hard`;
- texture: a content library texture into the emissive slot of a lit
  material (Floor, White_Wine.001; the default scene imports
  `SM_Deccer_Cubes_Textured.glb` for its texture first), measured in runs of
  its own;
- light add / remove: an unshadowed point light. The default scene's four
  directional lights shade in loops, so `LIGHT_COUNT_POINT_NOT_SHADOWMAPPED`
  goes from 0 to 1; Bistro's 43 lights shade clustered, where no light count
  reaches the key;
- cluster: the automatic threshold (16 lights). The default scene gets 12
  lights unmeasured and the 17th measured (loops to clustered), then loses it;
  Bistro loses 27 lights in one deletion (clustered to loops), then gets one
  back.

| scene | edit | specialized_only ms | builds, pipelines | generic_then_specialized ms | builds, pipelines |
|---|---|---|---|---|---|
| default | material | 49.0 (45.6-49.5) | 1 S, 1 in 20 ms | 329.0 (319.1-330.0) | 1 G, 1 in 292 ms |
| default | preset | 145.1 (139.3-145.2) | 3 S, 3 in 78 ms | 425.9 (424.8-433.0) | 3 G, 3 in 362 ms |
| default | texture | 105.4 (104.0-135.0) | 1 S, 1 in 84 ms | 378.9 (371.4-384.5) | 1 G, 1 in 342 ms |
| default | light add | 229.0 (222.9-239.8) | 5 S, 5 in 105 ms | 2.1 (2.0-2.8) | none |
| default | light remove | 1.6 (1.6-1.7) | none | 1.6 (1.6-1.7) | none |
| default | cluster up | 255.9 (238.2-258.2) | 5 S, 5 in 136 ms | 695.5 (686.8-709.2) | 5 G, 5 in 556 ms |
| default | cluster down | 2.0 (2.0-2.8) | none | 2.1 (2.1-2.7) | none |
| Bistro | material | 54.9 (49.5-56.4) | 1 S, 1 in 19 ms | 375.4 (359.9-383.9) | 1 G, 1 in 314 ms |
| Bistro | preset | 312.3 (303.5-316.8) | 6 S, 6 in 178 ms | 578.2 (568.9-579.7) | 4 G, 5 in 460 ms |
| Bistro | texture | 203.3 (196.6-205.0) | 1 S, 1 in 166 ms | 359.9 (354.1-359.9) | 1 G, 1 in 315 ms |
| Bistro | light add / remove | 2.0 / 2.1 | none | 2.9 / 2.4 | none |
| Bistro | cluster down | 252.8 (247.7-259.5) | 6 S, 6 in 108 ms | 542.5 (539.0-557.9) | 4 G, 5 in 432 ms |
| Bistro | cluster up | 2.4 (2.4-3.0) | none | 2.5 (2.5-3.1) | none |

(S: specialized variants built in the frame; G: generic shaders built in the
frame.)

- R18 holds only for the edits that need no new key: a light removed, a
  threshold crossed back to keys that exist, and every light edit in a
  clustered scene. Every edit that makes a key exceeds it on both paths.
- A synchronous specialized key costs its SPIR-V compile (20 - 35 ms) and
  its pipelines: 18 - 20 ms for an unlit color pipeline, 84 ms (default) and
  166 ms (Bistro) for a lit textured one. The default scene's light add
  compiles its five keys one after another (about 22 ms each, 110 ms of the
  229 ms frame) and then makes their five pipelines in one batch; alone such
  a pipeline takes 18 ms, five together 90 - 99 ms each.
- Where the generic edit frame goes (a per-pipeline timing prototype,
  reverted): the frame builds the new generic key's shader synchronously
  (R10; SPIR-V 25 - 35 ms, as a specialized one) and its color pipelines in
  the frame batch, where the driver takes 290 - 345 ms for one generic
  `Polygon Fill` pipeline and 350 - 500 ms each when five are made together.
  The specialized variant then builds in the background in 20 - 100 ms. The
  stand-in costs more than the variant it stands in for. With `BXDF_MODEL`
  literal in the generic shaders (a class token prototype, reverted) the
  generic batches fall by about half (preset 362 to 210 ms, cluster up 556
  to 290 ms), with the six light counts literal too the preset batch falls to
  162 ms; the generic pipelines stay about twice the specialized ones.
- A light count edit is the one edit the generic path wins: the light counts
  are run-time axes, so the new keys resolve on the generic shader that drew
  the scene at startup, whose color pipelines exist (2.1 ms against 229 ms).
  Every other edit changes a compile-time axis and keys a new generic shader.
- The hybrid (specialized keys at startup, a generic stand-in for keys an
  edit first needs) has two forms. With the stand-in built at the edit it is
  the generic column above: slower than `specialized_only` for every edit
  (Bistro's scene keys are built specialized at scene open, so its cluster
  down, 542 ms against 253 ms, is this form). With the stand-ins built ahead
  in the background (the generic shaders of the scene's color keys and their
  color pipelines) a light count edit draws as the generic path does, 2.1
  ms; the default scene's stand-ins are two generic shaders with one color
  pipeline each (290 - 345 ms of driver time per pipeline, cold). Only light
  count edits within loops mode gain: texture, material, preset and threshold
  edits change compile-time axes.
- Step 17's trigger is met (texture assignments of 105 - 203 ms on
  `specialized_only`, 44 - 56 ms on an unlit material, and 360 - 380 ms on
  the generic path), but run-time texture
  axes do not shorten that frame: `specialized_only` builds the specialized
  variant synchronously whatever the generic key, and on the generic path
  the stand-in pipeline costs 315 - 345 ms. They would pay only under a
  hybrid with the stand-ins built ahead. Step 18 is in the same position.
- A Bistro material edit holds the main thread 17 - 18 ms on both paths,
  outside any shader build.

### Graphics pipeline libraries (implementation step 20e)

The setup and command lines of step 3; one Release editor of fe4b19718 with
`VK_EXT_graphics_pipeline_library` behind a `Vulkan_config` flag, run with
the flag off ("off": the extension is not enabled and every pipeline is
created whole, as at fe4b19718, the only differences being a mutex per
pipeline bind and the pipeline state copied into a heap object) and on
("on"), interleaved: one run per scene, case, path and flag in turn, five
rounds, the flag order alternating per round. With the flag on, a pipeline
created for a draw was first probed in the pipeline caches with
`VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT` (taken whole on a
hit), else linked without link-time optimization from four libraries
shared by part and state (vertex input, pre-rasterization, fragment,
fragment output), and its whole pipeline was built on one background thread
and installed at the next frame slot acquisition; the background variant
builds of D12.3 created whole pipelines as before. A cell is the median
(range); first-draw render phase and render pipeline time as in step 20b
(on: the probe, the libraries and the link); the GPU times are the rest
medians after every background owner drained, so after the replacements.
The longest tick is from the start to the drain (default scene).

| scene | case | path | start s off | start s on | first-draw render ms off / on | largest frame batch ms off / on | render pipelines ms off / on | longest tick ms off / on | GPU ms viewport off / on | replacements on: done s, count (ms) |
|---|---|---|---|---|---|---|---|---|---|---|
| default | cold | specialized_only | 1.68 (1.66-1.72) | 1.71 (1.67-1.78) | 189 / 212 | 120 / 137 | 453 / 469 | 1.4 / 1.5 | 0.885 / 0.880 | 1.88, 20 (435) |
| default | cold | generic_then_specialized | 1.79 (1.78-1.81) | 1.81 (1.79-1.84) | 193 / 204 | 128 / 134 | 464 / 483 | 4.0 / 4.3 | 0.883 / 0.882 | 2.01, 20 (474) |
| default | warm | specialized_only | 0.92 (0.90-0.93) | 0.93 (0.91-0.93) | 37 / 37 | 6 / 6 | 22 / 23 | 1.9 / 1.6 | 0.726 / 0.725 | none |
| default | warm | generic_then_specialized | 0.93 (0.92-0.94) | 0.93 (0.89-0.95) | 37 / 37 | 6 / 6 | 28 / 30 | 2.2 / 2.0 | 0.727 / 0.727 | none |
| Bistro | cold | specialized_only | 3.43 (3.39-3.95) | 3.49 (3.35-3.57) | 279 / 321 | 234 / 280 | 1500 / 1806 | - | 0.726 / 0.714 | 4.51, 23 (1423) |
| Bistro | cold | generic_then_specialized | 3.56 (3.51-3.61) | 3.54 (3.51-3.64) | 315 / 320 | 261 / 273 | 1700 / 1766 | - | 0.742 / 0.757 | 4.61, 23 (1450) |
| Bistro | warm | specialized_only | 2.45 (2.45-2.47) | 2.46 (2.44-2.50) | 49 / 48 | 12 / 11 | 109 / 99 | - | 0.678 / 0.687 | none |
| Bistro | warm | generic_then_specialized | 2.47 (2.42-2.53) | 2.45 (2.42-2.51) | 49 / 48 | 11 / 12 | 101 / 109 | - | 0.674 / 0.694 | none |

`--edit --edits material,preset,texture,light,cluster`, cold, three rounds
interleaved the same way (longest tick ms of the edit window; the frame's
pipeline batch of the first run):

| scene | edit | specialized_only off | specialized_only on | generic_then_specialized off | generic_then_specialized on |
|---|---|---|---|---|---|
| default | material | 49.1 (1 in 19 ms) | 48.8 (1 in 20 ms) | 325.2 (1 in 291 ms) | 329.6 (1 in 294 ms) |
| default | preset | 141.9 (3 in 80 ms) | 142.2 (3 in 81 ms) | 425.8 (3 in 356 ms) | 442.6 (3 in 366 ms) |
| default | texture | 106.8 (1 in 78 ms) | 108.7 (1 in 85 ms) | 378.2 (1 in 341 ms) | 390.6 (1 in 362 ms) |
| default | light add | 207.4 (5 in 111 ms) | 213.6 (5 in 111 ms) | 1.8 | 1.7 |
| default | cluster up | 252.0 (5 in 134 ms) | 278.6 (5 in 144 ms) | 693.9 (5 in 532 ms) | 735.5 (5 in 543 ms) |
| Bistro | material | 57.7 (1 in 23 ms) | 56.9 (1 in 20 ms) | 361.2 (1 in 319 ms) | 363.6 (1 in 318 ms) |
| Bistro | preset | 331.1 (6 in 180 ms) | 322.7 (6 in 184 ms) | 575.2 (5 in 470 ms) | 571.8 (5 in 456 ms) |
| Bistro | texture | 204.3 (1 in 168 ms) | 214.5 (1 in 178 ms) | 449.2 (1 in 410 ms) | 473.3 (1 in 432 ms) |
| Bistro | cluster down | 262.9 (7 in 112 ms) | 285.7 (7 in 118 ms) | 604.4 (6 in 466 ms) | 630.0 (6 in 480 ms) |

- Reverted (design D21.6): no start is faster beyond the spread, warm
  starts are equal, and no edit frame is shorter; the first-draw batch is
  longer cold (Bistro 280 against 234 ms on `specialized_only`), and the
  cold runs build every pipeline a second time in the background (about
  1.4 s summed on Bistro, done 4.5 - 4.6 s after the first log line).
- Where the time goes (a per-part timing of one cold default-scene run):
  the fragment shader library costs what the whole pipeline costs, the
  pre-rasterization library 2 - 16 ms, the vertex input and fragment output
  libraries and the link under 0.1 ms. The generic `standard` shader's
  fragment library took 273 - 341 ms against 288 - 338 ms for its whole
  pipeline; the specialized startup ones 101 - 110 ms against 100 - 112
  ms. The NVIDIA driver compiles the fragment shader fully when it makes the
  library, so compiling without link-time optimization saves nothing, and
  the pipelines of one batch or one edit rarely share a fragment library
  (each key is its own shader).
- The cache probe works: warm runs made no library and queued no
  replacement, every pipeline being a cache hit at under 0.1 ms.
- Linked pipelines left unoptimized (`specialized_only`, cold, three
  rounds against the flag on) drew the viewport in 0.878 against 0.867 ms
  (default) and 0.718 against 0.707 ms (Bistro) at rest, within the spread.
- The implementation (a `Graphics_pipeline_description` with the pipeline's
  Vulkan state by value, a `Pipeline_library_cache`, a `Pipeline_optimizer`
  thread and its `render_pipeline_optimizer` background work owner, six
  `erhe_graphics_gpu_tests` cases) passed its checks with no validation
  message; a driver whose library compile is cheaper than its whole
  pipeline (Mesa, mobile) is where it could pay, and is not measured here.

### Edit frames (implementation step 20f)

The frame's missing keys collected, built together, then resolved
(`doc/erhe/shader_variants.md` "Edit frames"). Longest tick of the edit,
ms, median (min-max) of 3 warm rounds, Release NVIDIA, default scene,
`specialized_only`, `shader_start_bench.py --edit --edits
light,cluster,preset,material --until rest`; A before the change, B after.

| edit | keys | A | B | B shader builds | pipeline batch |
|---|---|---|---|---|---|
| material edit | 1 | 110.1 (101.2-111.5) | 104.1 (103.6-114.3) | 1 alone, 92 ms | 1 in 18 - 22 ms |
| preset change | 3 | 147.2 (137.3-150.1) | 114.9 (104.6-116.4) | 3 together, 24 - 27 ms | 3 in 88 - 94 ms |
| light add | 3 | 150.5 (149.6-156.5) | 114.6 (106.8-115.9) | 3 together, 24 - 26 ms | 3 in 91 - 95 ms |
| cluster up | 3 | 169.5 (160.7-170.1) | 137.0 (136.3-147.7) | 3 together, 23 - 26 ms | 3 in 111 - 114 ms |

- Each edit of several keys is 32 - 36 ms shorter; a one-key edit is
  unchanged. The pipeline batch is what remains of these edit frames.
- Start (`--quick`, cold, 3 rounds): A 1.71 s, B 1.68 s, no regression.
  The collect pass runs the frame's requesters a second time; a frame
  that changes nothing passes their gates without walking a list.

### Generic path as the default, edit frames without generic builds (implementation step 20g)

The editor's default path is `generic_then_specialized` (user ruling
2026-12-27); a frame's collect pass records a key whose generic shader is
not built as a specialized request (`doc/erhe/shader_variants.md` "Edit
frames"). Longest tick of the edit, ms, median of 3 warm rounds, Release
NVIDIA, default scene, `--edit --edits light,cluster,material,preset,texture
--until rest` (edits run in the table's order and are not undone); old: the
binary before the change.

| edit | old `specialized_only` | old generic | new generic |
|---|---|---|---|
| material edit | 104.2 | 372.6 | 102.4 |
| preset change | 114.4 | 385.2 | 115.3 |
| texture assign | 98.7 | 354.9 | 97.9 |
| light add | 136.5 | 2.4 | 141.3 |
| cluster up | 169.3 | 589.0 | 165.5 |

- Every edit that needs a new generic key now costs what it costs on
  `specialized_only`; none builds a generic shader.
- Light add after the preset change regresses from 2.4 to 141 ms: the
  preset change moved every key to generic keys that are now not built, so
  the light count edit has no stand-in either. A following run-time edit
  stays cheap only once the new generic shaders and their pipelines exist,
  built in the background after the edit (not done).
- Start (`--quick`, cold, 7 rounds): `specialized_only` 1.68 s,
  generic default 1.79 s (+0.10 s, accepted by the ruling). Warm start and
  drain unchanged against the old generic binary (1.00 / 1.10 s).

### Background generic shaders (implementation step 20h)

After an edit frame builds keys specialized because their generic shaders
are not built, those generic shaders and their pipelines (the states the
keys' draws created) build in the background on one build executor task,
and are stored only when their pipelines exist (`doc/erhe/shader_variants.md`
"Edit frames"). Longest tick of the edit, ms, median of 3 warm rounds,
Release NVIDIA, default scene, `--edit --edits material,preset,light,cluster,texture
--until rest --path generic_then_specialized` (edits wait for the drain,
which now includes the background generics; not undone); old: the binary
before the change.

| edit | old | new |
|---|---|---|
| material edit | 105.7 | 106.2 |
| preset change | 113.9 | 116.9 |
| texture assign | 96.4 | 122.5 |
| light add (after the preset change) | 138.9 | 2.2 |
| cluster up | 162.2 | 177.9 |

- A background generic shader with its pipeline takes 360-450 ms on one
  worker; the preset change queues 3 (about 1.2 s), the material edit 1.
- While they build the longest tick after the edit frame is 2.9-3.4 ms
  (rest median 1.28 ms; budget 10 ms over), measured over 1500 ticks.
- Texture assign and cluster up run with the earlier edits' generic shaders
  built; their first frames create more specialized pipelines (texture
  1 in 96 vs 78 ms, cluster 5 in 148 vs 137 ms), within run-to-run spread of
  the pipeline creation but not yet explained.
- Start (`--quick`, cold, generic path): 1.79 s old, 1.78 s new; no
  background generic builds at start.


### Edits on stand-ins (implementation step 20i)

The generic key axes each edit changes on the default scene: the material
edit (set unlit) `SPECULAR_ANTI_ALIASING` (zero on keys that are not
anisotropic), the preset change `SHADOW_FILTER`, the texture assign
(emissive into an empty slot) `USE_EMISSION_TEXTURE` with the texture
coordinate varying, cluster up `LIGHT_SHADING_CLUSTERED`. The five texture
axes are class `primitive` now (`doc/erhe/shader_variants.md` "Axis
classes"). Longest tick of the edit, ms, median (min - max) of 3 warm
rounds, Release NVIDIA, default scene, same invocation as step 20h; old:
the binary before the change.

| edit | old | new |
|---|---|---|
| material edit | 103.2 (102.5 - 110.2) | 106.3 (105.5 - 107.7) |
| preset change | 125.7 (125.5 - 126.9) | 126.2 (120.2 - 129.2) |
| texture assign | 122.1 (119.9 - 125.4) | 1.9 (1.9 - 2.3) |
| light add | 2.5 | 1.8 |
| cluster up | 183.2 (177.9 - 184.9) | 177.6 (165.6 - 180.4) |

- Start (`--quick`, cold, generic path, old / new): default 1.81 / 1.78 s,
  Bistro 3.47 / 3.47 s; render pipelines 461 / 465 ms and 1494 / 1492 ms.
  GPU at rest: viewport 0.727 ms both (the specialized variants draw).
- `SPECULAR_ANTI_ALIASING` as class `environment` put the unlit material
  on its generic shader, but its draw needed a new pipeline on it: the
  material edit took 349.6 ms against 101.1 ms, so the axis stays
  `compile_time`. `SHADOW_FILTER` and `LIGHT_SHADING_CLUSTERED` stay
  `compile_time` by the earlier pipeline cost measurement (Bistro 14.0 s).
- The step 20h rise of texture assign and cluster up is run-to-run spread:
  the same binary measured texture assign 108 ms (1 run) and 122 ms (3
  runs) in two invocations, and the old side of this table built its
  texture pipeline in 94 - 100 ms with no background build running (the
  drain waits for them). The cluster frame's pipelines took 143 - 151 ms on
  the old side, where the pipeline cache writer's write (about 5 MB) came
  just before them, and 131 - 143 ms on the new side, where it came after.

### Remaining edit stalls (implementation step 20j)

The unlit edit's 350 ms generic pipeline of step 20i came from a generic
shader with no pipelines: at a warm start the specialized variants publish
before any draw stands in, so the generic shaders are built and their
pipeline states recorded, but no generic pipeline is ever created. The
drain follow-up (`doc/erhe/shader_variants.md` "Drain follow-up") creates
the drawn generics' pipelines and builds their `LIGHT_SHADING_CLUSTERED`
twins in the background; `SPECULAR_ANTI_ALIASING` is class `environment`.
Longest tick of the edit, ms, median (min - max) of 3 warm rounds, Release
NVIDIA, default scene; old: the binary of step 20i.

| edit | old | new |
|---|---|---|
| material edit (unlit) | 105.2 (103.6 - 108.6) | 2.4 (2.1 - 2.8) |
| preset change | 122.6 (119.4 - 126.3) | 114.4 (106.1 - 116.9) |
| texture assign | 2.6 | 2.8 |
| light add | 1.8 | 3.9 (3.0 - 4.2) |
| cluster up | 169.5 (169.2 - 178.7) | 3.1 (2.5 - 3.1) |
| cluster down | 3.0 | 2.4 |

- Start (`--quick`, cold, generic path, old / new): default 1.80 / 1.83 s,
  Bistro 3.51 / 3.50 s (under the 0.05 s threshold). Warm default start
  1.00 / 1.00 s; drain 1.10 / 1.12 s, the follow-up counting as background
  work.
- Follow-up cost, default scene: at the start 3 generics' pipelines and 2
  twins, 26 ms warm and 1.9 s cold (one worker, longest piece 554 ms);
  later drains add 1 - 2 twins of about 450 - 500 ms each. Bistro's keys
  are built by the scene's prewarm walk, which ends no drain, so Bistro
  gets no follow-up.
- The shadow filter preset stays a specialized build in the edit frame: its
  axis has 7 values and the twin form would build the generics of each.

### Follow-up after a scene walk (implementation step 20k)

A scene's prewarm walk ends no drain, so step 20j gave Bistro no follow-up.
`queue_scene_walk_generics()` (`doc/erhe/shader_variants.md` "Drain
follow-up") builds the walk keys' generic shaders with the pipelines of the
scene's first frame, and the lit ones' twins, in the background. Longest tick
of the edit, ms, median (min - max) of 3 warm rounds, Release NVIDIA,
Bistro; old: the binary of step 20j.

| edit | old | new |
|---|---|---|
| material edit (unlit) | 109.9 (103.7 - 111.8) | 15.6 (15.4 - 15.6) |
| texture assign | 174.7 (172.7 - 175.5) | 5.8 (5.7 - 5.9) |
| light add | 2.6 | 2.8 |
| light remove | 2.1 | 2.3 |
| cluster down | 404.0 (402.8 - 404.9) | 338.2 (336.6 - 339.5) |
| cluster up | 2.7 | 2.3 |

- The material edit's 15.6 ms is main thread time, the same on both sides.
- Cluster down still creates one generic pipeline in its frame (338 ms): a
  pipeline state recorded after the follow-up started is on no generic.
- Start (`--quick`, cold, generic path, old / new): default 1.80 / 1.81 s,
  Bistro 3.47 / 3.48 s (under the 0.05 s threshold). Warm Bistro start
  2.52 / 2.48 s, drain 2.51 / 2.56 s.
- Bistro follow-up: 9 generics and 2 twins, 87 ms warm, 4.0 s cold on one
  worker. Longest tick between the start and the drain, cold: default 3.7
  ms, Bistro 3.3 ms (rest median 1.6 and 1.4 ms).

### Late pipeline states (implementation step 20l)

A pipeline state first drawn after its generic shader was stored, or after a
twin copied the generic's states, reached no generic, so cluster down still
created one generic pipeline in its frame. Such a state is now recorded on the
stored generic and on its `LIGHT_SHADING_CLUSTERED` twin, and its pipeline is
created in the background (`doc/erhe/shader_variants.md` "Drain follow-up").
Longest tick of the edit, ms, median (min - max) of 3 warm rounds, Release
NVIDIA; old: the binary of step 20k.

| scene | edit | old | new |
|---|---|---|---|
| Bistro | cluster down | 339.4 (338.6 - 340.5) | 2.3 (2.1 - 3.3) |
| Bistro | material edit (unlit) | 15.8 | 15.9 |
| Bistro | texture assign | 5.8 | 6.1 |
| Bistro | light add / remove | 3.2 / 2.3 | 2.7 / 2.1 |
| Bistro | cluster up | 2.7 | 2.5 |
| default | cluster down | 3.4 | 2.6 |
| default | other edits | 1.8 - 2.9 | 1.7 - 3.1 |

- Start (`--quick`, cold, generic path, old / new): default 1.82 / 1.79 s,
  Bistro 3.48 / 3.48 s (under the 0.05 s threshold). Warm Bistro start
  2.51 / 2.48 s, drain 2.58 / 2.63 s.

### Generic-first startup (implementation step 19b)

The generic path's extra cold start was the init walk: it built the content
library and preview materials' generic shaders too (103 generic keys, about
210 ms, against 53 specialized keys and about 110 ms). The library walk now
runs on every path, collecting generic keys on a generic path, and its builds
start after the first frame batch with a scene's draw-list pipelines
(`doc/editor/prewarm.md` "Library walk"); started at once they slowed that
batch from 121 ms to 452 ms (start 2.10 s). Start, s, `--quick` cold, median
(min - max) of 3 rounds, Release NVIDIA, one binary A/B by
`shader_variant_path`:

| scene | specialized_only before | generic before | specialized_only after | generic after |
|---|---|---|---|---|
| default | 1.70 (1.69 - 1.72) | 1.80 (1.79 - 1.99) | 1.69 (1.68 - 1.70) | 1.67 (1.67 - 1.68) |
| Bistro | 3.40 - 3.44 | 3.48 | 3.35 (3.35 - 3.52) | 3.33 (3.33 - 3.37) |

- Init prewarm on the generic path: 45 generic keys, 80 - 90 ms; the library
  batch (58 keys) builds after frame 2 in about 0.4 - 0.8 s. On Bistro the
  startup scene is empty and the library batch (8 keys) starts after
  Bistro's first-draw batch.
- Edits, generic path, default scene, 3 warm rounds, longest tick median:
  material 2.2, texture 2.0, light add / remove 2.0 / 3.0, cluster up / down
  2.4 / 2.5 ms.

### Format survey (implementation step 21)

Render pipelines of a cold session (generic path, Release NVIDIA), from a
temporary log in `vkCreateGraphicsPipelines()`; ms is one creation:

| pipeline | color / depth, samples | count default / Bistro | ms each | created |
|---|---|---|---|---|
| Polygon Fill (standard) | rgba16f / d32s8, 4 | 2 / 5 + 1 | 115 - 220 (Bistro later one 330) | frame batch, its critical path |
| Grid, Sky, Occlusion test | rgba16f / d32s8, 4 | 1 each | 56, 30, 13 - 20 | frame batch |
| Shadow Renderer / Shadow Tint (standard) | r11g11b10 + r32f (2 or 3 attachments) / d24s8, 1 | 1 - 5 / 7 | 13 - 39 | init prewarm, frame batch |
| Shadow front-face / depth clamp twins, ImGui rgba twin | as their first | 3 + 1 | 0.01 | same shader modules |
| Post-processing (6) | rgba16f / -, 1 | 6 | 7 - 14 | serial in the draw (before) |
| Overlay copy | rgba16f / d32s8, 4 | 1 | 7 - 10 | serial in the draw (before) |
| ImGui, Text | bgra8 srgb / -, 1 | 1 each | 13 - 18 | serial, frame 1 and init |

- No pipeline pair differs only by render pass format, sample count or
  dynamic-able state and costs a compile: such twins share their shader
  modules and NVIDIA creates the second in 0.01 ms. Unifying formats or
  making cull / depth / stencil state dynamic removes nothing here; every
  costly pipeline has its own shader modules, and the batch is bounded by
  the standard shader's Polygon Fill compile.
- The serial post-processing pipelines and the overlay copy (default scene
  about 70 ms after frame 2's batch) now join the frame batch: the
  post-processing node sizes its pyramid in its pre-execute hook and
  requests them. Default frame 2: 12 pipelines together in 117 ms, where
  5 in 121 ms plus 70 ms serial were. On Bistro the post-processing set is
  created on frame 2 before the scene loads, so only the overlay copy
  (about 8 ms) left the critical path.
- Start, s, `--quick` cold, generic path, A = HEAD, B = this step:
  default 1.69 (1.68 - 1.70) / 1.63 (1.61 - 1.64), -0.059 (ranges apart);
  Bistro 3.34 (3.34 - 3.38) / 3.35 (3.29 - 3.46), under the 0.05 s
  threshold.

Library collect (implementation step 20o). The collect of a scene's content
library ran `prewarm_standard_variants()` once per color pass and shadow
tint value (85 calls on Bistro), each deriving the same 206 materials x 8
formats; now one `prewarm_material_variants()` call per scene root derives
each once per environment and applies the passes' distinct force masks.
Cold, generic path, Release NVIDIA, Bistro, A = HEAD 2e3281f20, B = this
step, 3 rounds each:

| measure | A | B |
|---|---|---|
| library collect, ms (93 keys) | 133.5 | 2.6 - 3.2 |
| start s, `--until rest` | 3.50 (3.43 - 3.57) | 3.38 (3.36 - 3.41), ranges apart |
| drain s, `--until rest` | 7.66 (7.12 - 7.71) | 7.80 (7.72 - 7.82) |
| longest tick after start, ms (rest median 1.4) | 3.0 - 3.4 | 3.5 - 4.0 |
| start s, `--quick` Bistro | 3.46 (3.42 - 3.46) | 3.47 (3.33 - 3.48), under 0.05 s |
| start s, `--quick` default | 1.61 (1.60 - 1.64) | 1.60 (1.59 - 1.70), under 0.05 s |

### Final pass, Vulkan (implementation step 26)

The setup and command lines of step 3 with `--until drain` and `--path`
per column; NVIDIA driver 620.73.04, cold runs with
`__GL_SHADER_DISK_CACHE=0`. Seconds, median (min - max) of 5 runs:

| scene | case | specialized_only start | specialized_only drain | generic_then_specialized start | generic_then_specialized drain | generic_only start | generic_only drain |
|---|---|---|---|---|---|---|---|
| default | cold | 1.50 (1.45 - 1.63) | 2.70 (2.67 - 2.90) | 1.52 (1.50 - 1.52) | 3.92 (3.90 - 3.93) | 1.75 (1.75 - 1.77) | 2.15 (2.14 - 2.16) |
| default | warm | 0.91 (0.89 - 0.91) | 1.00 (0.96 - 1.00) | 0.92 (0.91 - 0.93) | 1.00 (1.00 - 1.01) | 0.90 (0.90 - 0.93) | 1.00 (1.00 - 1.00) |
| Bistro | cold | 3.03 (3.01 - 3.57) | 4.89 (4.88 - 5.45) | 3.17 (3.04 - 3.19) | 6.79 (6.40 - 6.82) | 3.46 (3.30 - 3.48) | 4.27 (4.15 - 4.29) |
| Bistro | warm | 2.47 (2.45 - 2.49) | 2.59 (2.58 - 2.61) | 2.46 (2.45 - 2.47) | 2.54 (2.53 - 2.55) | 2.45 (2.42 - 2.46) | 2.48 (2.45 - 2.50) |

- Against step 3 (`specialized_only`, start): cold default 8.71 -> 1.50 s
  (generic default path 1.52 s), warm default 1.31 -> 0.91 s (0.92 s), cold
  Bistro 6.96 -> 3.03 s (3.17 s), warm Bistro 2.78 -> 2.47 s (2.46 s).
- The three paths start within 0.45 s of each other in every row; the
  default path's lead is in the edit frames ("Edit stalls" onward); its cold
  drain is the longest of the three.

Windows, AMD Radeon 890M, driver 26.12.1 (LLPC), Vulkan Release, default
scene, `generic_then_specialized`, end of tick 12, runs alternating with the
base build; seconds, median (min - max):

| commit | case | base | this work |
|---|---|---|---|
| fa43909c6 | cold | 14.78 (14.69 - 14.83) | 3.19 (3.17 - 3.22) |
| fa43909c6 | warm | 1.70 (1.69 - 2.33) | 1.26 (1.25 - 1.33) |
| c7bcc9603 (machine warm after builds) | cold | 16.85 (16.76 - 16.91) | 3.73 (3.65 - 3.87) |
| c7bcc9603 (machine warm after builds) | warm | 1.80 (1.80 - 2.95) | 1.39 (1.38 - 1.43) |

### Metal 4

Apple M4 Pro (12 cores), 24 GB, macOS 27.3.1, headless Release tree
`build_xcode_metal4`, `scripts/shader_start_bench.py`. A cold run removes
`spirv_cache/`, `pipeline_cache/` and the system's Metal shader cache of the
bench's own bundle identifier. That last cache hides the main cost: with it, a
start compiles about 280 Metal libraries in 8 ms. Cells are the median (min -
max) in seconds.

**Baseline** (step 22, the branch before steps 23 and 24, 5 runs; another
session's tests ran during part of the cold runs, so their spread is wide):

| scene | case | path | start | drain | SPIR-V ms | libraries ms | render pipelines ms | compute pipelines ms |
|---|---|---|---|---|---|---|---|---|
| default | cold | specialized_only | 4.05 (3.95 - 4.58) | 9.94 | 2593 | 16500 | 687 | 2682 |
| default | cold | generic_then_specialized | 4.32 (4.15 - 4.75) | 11.79 | 2348 | 18010 | 1485 | 2975 |
| default | warm | specialized_only | 0.86 (0.84 - 0.87) | 1.82 | 663 | 393 | 11 | 9 |
| default | warm | generic_then_specialized | 0.85 (0.84 - 0.88) | 1.40 | 674 | 399 | 11 | 11 |
| Bistro | cold | specialized_only | 6.33 (5.69 - 7.04) | 12.53 | 12538 | 25811 | 979 | 3479 |
| Bistro | cold | generic_then_specialized | 6.08 (5.58 - 7.09) | 16.87 | 6676 | 32647 | 4716 | 4226 |
| Bistro | warm | specialized_only | 2.39 (2.38 - 2.40) | 3.57 | 3112 | 2145 | 12 | 22 |
| Bistro | warm | generic_then_specialized | 2.40 (2.39 - 2.43) | 3.13 | 1856 | 1913 | 15 | 18 |

The times of the builds are summed over all threads. Pipeline creation does
not dominate a cold start here (R22): Metal library compiles do. About 2 s of
the default scene's 4 s went to some 30 small programs (debug lines, content
line ribbons, post-processing, ImGui, text) built one by one on the main
thread, about 60 ms each; on Vulkan the same programs take about 0.2 s.

**Techniques** (step 24, M4), cold start on `generic_then_specialized`:

| technique | default | Bistro | decision |
|---|---|---|---|
| a program's stages compile at the same time, and the debug line, content line and post-processing programs build in parallel (5 rounds, A/B) | 4.03 (3.96 - 4.04) -> 2.63 (2.60 - 2.67) | 5.57 (5.53 - 5.92) -> 4.20 (4.16 - 4.25) | adopted |
| one library per distinct MSL source (3 rounds) | 3.99 -> 4.03, ranges overlap | - | reverted |
| `shouldMaximizeConcurrentCompilation` (3 rounds) | 4.05 -> 4.01 | - | reverted; the device allows 12 concurrent compiles without it |

Only 135 - 164 of a cold run's 364 - 778 libraries are distinct, but Metal's
own cache serves a repeated source in 0.1 ms, so sharing them gains nothing.
Asynchronous pipeline creation (D23.6) is not built: the first frame's
pipelines are created in one parallel batch (D12.6), whose 0.2 s is that of
its slowest pipeline.

**Archive generations** (step 23): a drained cold run writes generation 1 (73
pipelines, 5.4 MB). A `generic_only` run (54 of 54 from archive), a run ended
before its drain (64 of 64) and a full run (69 of 69 at the startup line) then
write nothing and find everything. Opening and checking takes 8 ms for one
generation and 57 ms for eight of 5.4 MB each. In a standalone check a pipeline
of any of 16 lookup archives was served in about 0.02 ms, against 18 ms for a
compile.

**Edits and the default path** (default scene, cold, after step 24, 3 runs;
longest tick in ms):

| edit | specialized_only | generic_then_specialized |
|---|---|---|
| material | 166 (163 - 169) | 2.2 |
| preset (shadow filter) | 331 (328 - 337) | 327 (326 - 329) |
| texture assign | 336 (307 - 346) | 2.3 |
| light add | 386 (358 - 397) | 2.5 |
| cluster up | 417 (382 - 421) | 2.9 |
| shader file | 10269 (10099 - 10352) | 3948 (3929 - 3969) |

Both paths start equally fast (2.72 against 2.74 s cold), so the edits decide:
the Metal 4 default is `generic_then_specialized`, as on Vulkan. The preset
and the shader file edit miss R18 on both paths.

**GPU time and ticks at rest** (R19, warm, 3 runs; medians in ms; the
longest tick with its range):

| scene | path | viewport GPU | shadow GPU | tick | longest tick |
|---|---|---|---|---|---|
| default | specialized_only | 0.862 | 0.908 | 1.75 | 2.29 (2.06 - 3.42) |
| default | generic_only | 1.398 | 0.890 | 2.29 | 2.84 (2.83 - 2.97) |
| Bistro | specialized_only | 3.220 | 2.900 | 4.13 | 5.64 (5.53 - 6.78) |
| Bistro | generic_only | 4.558 | 3.099 | 5.47 | 6.90 (6.50 - 10.94) |

The viewport costs 1.62 times `specialized_only` in the default scene, above
the bound of R19 (1.5), and 1.42 times in Bistro. The shadow passes and the
ticks are within it. On `generic_then_specialized` the cost lasts until the
drain; the baseline measured the same viewport time at rest on it as on
`specialized_only`. User ruling 2026-12-28: the miss of R19 in the default
scene is accepted, since it lasts only until the drain; no work is planned.

**Build count and switch limit** (M3, cold, `generic_then_specialized`, 3 runs
beside 3 of the defaults; drain in seconds, defaults -> value):

| setting | default scene | Bistro |
|---|---|---|
| build count 1 | 12.84 -> 18.26 | 15.61 -> 15.53 |
| build count 2 (other work ran during some runs) | 11.80 -> 15.61, ranges overlap | 15.86 -> 15.99 |
| switch limit 1 | 12.60 -> 12.75 | 18.66 -> 16.43, ranges overlap |
| switch limit 8 | 15.98 -> 13.95, ranges overlap | 15.61 -> 15.29 |

The start does not change beyond the spread. With the defaults the longest
tick between start and drain is 2.7 - 17 ms (default) and 5 - 9 ms (Bistro, 22
of 24 runs; the other two, 47 and 118 ms, were in series repeated because other
work ran beside them).
No value is better, so both defaults stay (0: one build per background worker;
64).

**Images (R4, R20).** `shader_variant_verify.py` passes its switch, edit,
reload and failure groups. Of the images group 38 renders of the materials
scene are above 4/256: 337 of 153600 pixels with the default settings, largest
difference 87. The Metal backend differs at the same number of pixels by the
same amount (that render alone was compared there). There are two kinds:

- Shadow acne, most of the pixels. They lie on triangle edges of the spheres,
  where the shadow lookup's receiver plane differs: its input
  `v_view_relative_position` is bit-identical in both shaders and its
  screen-space derivative is not. Both images show acne there, on different
  pixels.
- 3 to 14 single pixels that differ without a shadow lookup too: `no_shadows`
  (14, largest difference 142), `lights_0` (8, largest 39), `debug_35`,
  `debug_39`, and the 7 left with the normal offset bias. Many are the same
  pixels in each of these renders. The cause is not traced; other shading that
  uses screen-space derivatives (texture level selection, the normal map)
  would fit.

The cause of the acne, as far as known, and what was ruled out are in
`doc/plans/shadow_robustness.md` "Metal". User ruling 2026-12-28: Metal 4
keeps `generic_then_specialized` as its default despite both kinds; the acne is
a follow-up there.

The images group runs on the Release tree on Metal 4: a Debug render of the
`lightmap` scene builds its specialized shaders one by one for over 10 s, and
the MCP server drops the request.
