# Shader variants: fast start with a generic shader, optimized variants in the background

Status: proposed

Requirements for starting the editor on a small set of generic shaders that
choose their behavior with run-time branches, and for building the
preprocessor-specialized variants of the current variant system
(`doc/erhe/shader_variants.md`) on throttled background threads, switching
each draw to its specialized variant once that variant is ready. It extends
`doc/erhe/shader_variants.md` and `doc/editor/prewarm.md`. The design that
meets it is `doc/plans/shader_variant_fast_start_design.md`; the build order
is `doc/plans/shader_variant_fast_start_implementation.md`.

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
  only generic shaders: those of the generic keys of the prewarm walk
  (`doc/editor/prewarm.md`). The specialized variants are built by R6.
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
  number of concurrent builds (setting; default from M3; at most the
  executor's worker count). The queue is a `Background_work_owner`. At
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
  debug mode, newly loaded content) draws with its generic shader on that
  frame and is queued for its specialized variant in the class R8 gives
  it; the frame that first needs it builds at most the generic shader of
  its generic key.
- R11. A specialized variant whose build fails keeps its draws on the
  generic shader, and the failure is logged once with the key. A hot
  reload (R14) queues it again.

### Persistent caches

- R12. Every pipeline built for a generic shader or a specialized variant
  goes through the backend's persistent pipeline cache: the
  `VkPipelineCache` on Vulkan and the pipeline archive on Metal 4.
- R28. The persistent pipeline cache keeps the pipelines of earlier runs
  through a run that does not build them: a `generic_only` run and a run
  that ends before its queue drains leave the next start as warm as they
  found it. On Metal 4 this changes what the archive keeps.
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
  `generic_then_specialized` (default on the S1 backends),
  `generic_only`, `specialized_only` (today's behavior: synchronous build
  before use, prewarm before the first frame; the S3 default and the
  default of `Shader_variant_cache` itself). The setting is readable and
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
  among them. The queue's concurrency (R7) and its pacing keep the build
  inside this budget.
- R19. The editor runs fluently on the generic shaders: with
  `generic_only`, every frame's time stays within 10 ms of the median
  frame time of the same view with `specialized_only`, in the default
  scene and in Bistro, Release build. The generic shaders' GPU frame time
  is part of M1 and enters the classification of R2.

### Verification

- R20. A test renders the default scene and a set of test scenes with
  `generic_only` and with `specialized_only` through `render_scene_image`
  and compares the images under the R4 tolerance. The scenes together draw
  every value of every run-time axis (of a count axis: 0, 1 and more than
  1) and every shader debug mode; the test
  reads the axis lists (R2) and fails for a run-time axis value no scene
  draws.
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
- R30. The first R22 breakdown sets a numeric cold start target per S1
  backend, recorded here; the work is done when R21 meets it.
  Provisional target until the user rules on it (implementation step 4):
  cold start on `generic_then_specialized` within 1.5 times the warm
  start on `specialized_only`, per backend and scene.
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
