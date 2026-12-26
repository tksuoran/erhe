# Shader variants: fast start with a generic shader, optimized variants in the background

Status: proposed

Requirements for starting the editor on a small set of generic shaders that
choose their behavior with run-time branches, and for building the
preprocessor-specialized variants of the current variant system
(`doc/erhe/shader_variants.md`) on throttled background threads, switching
each draw to its specialized variant once that variant is ready. It extends
`doc/erhe/shader_variants.md` and `doc/editor/prewarm.md`.

## Why

The first start of the editor (empty `spirv_cache/` and `pipeline_cache/`)
compiles every variant `prewarm_all()` gathers, synchronously, before the
first frame: GLSL -> SPIR-V (glslang), the shader module and the pipeline,
one per `Shader_key` in use. The number of keys grows with every axis of
`Shader_key`, so the time to the first frame grows with the axes and the
content. A variant first needed after startup (a material edit, a new
graphics preset value, a debug mode) compiles synchronously on the frame
that needs it and stalls that frame.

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
- **Start time**: the time from process start to frame 12
  (`Main loop: completed frame 12` in `logs/log.txt`).

## Scope

- S1. The editor on the Vulkan and Metal 4 backends, desktop.
- S2. The standard shader (`res/shaders/standard.{vert,frag}`) through
  `Shader_variant_cache`, and the pipelines made from its variants.
- S3. The editor on OpenGL, on the Metal backend and on Quest keeps today's
  behavior, the `specialized_only` path of R15. The OpenGL backend compiles the same
  variants through `Shader_variant_cache` (`glCompileShader` in
  `gl_shader_stages_prototype.cpp`); its background build needs worker
  contexts (`doc/plans/gl_worker_contexts.md`) and is later work.
- S4. The other startup programs (`renderers/programs.cpp`) stay as they
  are. This work adds no startup program: every shader it adds is built
  through `Shader_variant_cache` on demand.

## Requirements

### Generic path

- R1. The editor reaches its first frame after building only the generic
  shaders the startup content needs, together with their pipelines.
- R2. Each `Shader_key` axis is classified as run-time or compile-time, and
  the classification is part of the axis definition (the
  `ERHE_SHADER_BOOL` / `ERHE_SHADER_INT` X-macro lists). The axes that
  change the shader interface are compile-time: the vertex format and its
  attributes, the varying set, the fragment outputs and resource
  declarations of a pass kind (color, depth-only, shadow distance / cube,
  ID render, PVS, overdraw), the multiview view count, the fp16 type macros
  and the device capability defines. Every other axis is classified by the
  measurement M1.
- R3. The shader debug mode is a compile-time axis of the generic shader:
  the generic shaders with `Shader_debug::none` and the generic shaders of
  each debug mode are separate shaders.
- R4. A draw whose specialized variant is not ready draws with the generic
  shader of its generic key. Its image matches the specialized variant's
  image within 4/256 per channel at every pixel, checked by R20. The
  differences the implementation produces are measured and recorded here,
  and the tolerance is reviewed against them.
- R5. The values the generic shader branches on reach it through the data
  the draw already binds (material buffer, light block, draw / primitive
  record), or through fields added to those buffers; the generic shader
  receives no per-draw state outside the buffers the specialized variant
  binds.

### Optimized path

- R6. After the first frame, the editor builds the specialized variants of
  the keys in use on background threads: SPIR-V, shader module and
  pipeline for each render pass that draws the key.
- R7. The background build runs on the background executor
  (`doc/plans/worker_executors.md`) at lowered thread priority, with at most
  a configured number of concurrent builds (setting; default from M3).
- R8. The background build orders its queue by need: keys drawn in a
  visible view first, then keys of the loaded scenes, then the prewarm keys
  (content library materials, previews, other graphics preset values).
- R9. A specialized variant replaces the generic shader for its draws at a
  frame boundary, on the first frame after both its shader module and its
  pipeline are complete; the switch itself creates no GPU object on the
  render thread.
- R10. A key first needed after startup (material edit, preset change,
  debug mode, newly loaded content) draws with its generic shader on that
  frame and is queued for its specialized variant at the front of the
  queue (R8); the frame that first needs it builds at most the generic
  shader of its generic key.
- R11. A specialized variant whose build fails keeps its draws on the
  generic shader, and the failure is logged once with the key.

### Persistent caches

The SPIR-V cache (`spirv_cache/`) persists compiled shaders on every
backend that compiles through glslang. Pipelines persist on Vulkan, where
the one `VkPipelineCache` is read from and written to `pipeline_cache/`
(`doc/erhe/vulkan_backend.md` "Pipeline cache persistence"), and on Metal 4,
through its pipeline archive (`doc/erhe/metal4_backend.md` "Pipeline
archive"). The Metal backend keeps no pipeline state across runs.

- R12. Every pipeline built for a generic shader or a specialized variant
  goes through the backend's persistent pipeline cache: the
  `VkPipelineCache` on Vulkan and the pipeline archive on Metal 4.
- R13. With warm caches, startup takes the path that M2 measures as the
  fastest start: begin on the generic shaders and switch (R9), or build the
  cached specialized variants before the first frame.

### Hot reload

- R14. A saved edit of a shader source reloads the generic shaders at once
  and re-queues the specialized variants built from it; draws use the
  reloaded generic shader until their reloaded specialized variant is
  ready.

### Control and observation

- R15. A setting selects the path: `generic_then_specialized` (default on
  the S1 backends), `generic_only`, `specialized_only` (today's behavior:
  synchronous build before use, prewarm before the first frame; the S3
  default).
- R16. The editor reports the build state: queued, building and ready
  counts, and per draw (or per bucket) whether it draws with the generic
  shader or the specialized variant. The variant browser shows it, the log
  carries one summary line when the queue drains, and the MCP server has a
  query for it.
- R17. Automated runs wait for the queue to drain through the R16 MCP query
  or the summary log line (AGENTS.md "Waiting for the editor"); a check
  that compares images selects `generic_only` or `specialized_only`
  explicitly (R15).

### Frame-time budget

- R18. While the background build runs, every frame's time on the main and
  render threads stays within 10 ms of the frame time with the queue empty,
  in the default scene and in Bistro, Release build. The queue's
  concurrency (R7) and its pacing keep the build inside this budget.
- R19. The editor runs fluently on the generic shaders: their GPU frame
  time in the default scene and in Bistro is part of M1 and enters the
  classification of R2.

### Verification

- R20. A test renders the default scene and the shader test scenes with
  `generic_only` and with `specialized_only` and compares the images under
  the R4 tolerance.
- R21. A cold-start measurement (empty `spirv_cache/` and
  `pipeline_cache/`, `MESA_SHADER_CACHE_DISABLE=true`, `doc/testing.md`)
  and a warm-start measurement report the start time of each path and the
  time until the queue drains; the results are recorded in this plan
  before the work is considered done.

### Pipeline bringup

Vulkan pipelines are created whole (`vkCreateGraphicsPipelines`), one per
shader stages, vertex input, render pass format and pipeline state tuple,
with viewport, scissor and depth bias as the only dynamic state. Metal 4
compiles each render pipeline state synchronously through its
`MTL4::Compiler` (`metal4_pipeline_compiler.cpp`).

- R22. The cold start time is broken down into GLSL -> SPIR-V compile,
  shader module creation, pipeline creation and the rest of init, per S1
  backend; the breakdown is recorded here and repeated after each change
  this work makes (M4).
- R23. The startup pipelines (R1) are created in parallel on worker
  threads during init, wherever the backend allows concurrent pipeline
  creation (Vulkan; Metal 4 compiler).
- R24. Each pipeline bringup technique of M4 that lowers the start time on
  a backend is adopted on that backend, behind a `Device_info` capability
  flag set at device init.

## Measurements that decide the design

- M1. Axis classification (R2). For each candidate run-time axis (the
  material sub-key: bound samplers and their texgen modes, BxDF model,
  blending mode within a pass kind, circular brushed metal, layer
  materials, detail blend; the light counts per type; shadow filter;
  specular anti-aliasing; SDF raymarch), measure on the default scene and
  Bistro: the number of generic shaders and the cold start time with the
  axis run-time versus compile-time, and the GPU frame time of the generic
  shader against the specialized variants. An axis is run-time where it
  lowers the start time and the generic shaders' GPU frame time keeps the
  editor fluent; the results and the chosen classification are recorded
  here.
- M2. Warm-start strategy (R13): start time with warm caches for "generic
  first, then switch" and "cached specialized variants before the first
  frame", on Vulkan and Metal 4.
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
  - Metal 4: asynchronous pipeline compiles on the compiler, and compiled
    functions reused across pipelines that share a stage.
