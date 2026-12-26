# Shader variants fast start: implementation steps

Status: proposed

The build order for `doc/plans/shader_variant_fast_start_design.md`
(D-numbers). It meets `doc/plans/shader_variant_fast_start.md` (R-, S- and
M-numbers). A step is one commit unless it lists parts (a, b), which are
one commit each. A step is done when its verification passes. A done step
is removed from this list, and what it built is described in
`doc/erhe/shader_variants.md`, `doc/editor/prewarm.md`,
`doc/erhe/graphics.md`, `doc/erhe/vulkan_backend.md`,
`doc/erhe/metal4_backend.md` and `doc/editor/editor.md` "Worker
executors", in the commit that builds it.

Each step is one coder brief per commit
(`doc/agents/orchestration_harness.md`): the coder builds, runs the step's
own checks and leaves the changes uncommitted; the orchestrator reviews
the diff and commits. A step runs its own checks only (`AGENTS.md` "When
to run the slow test suites"). MCP tool changes go into
`config/editor/mcp_tools.json` and `doc/agents/mcp_server_usage.md` in the
step that makes them; a public API change of an `erhe::*` library adds its
`CHANGELOG.md` line in its commit.

## Measurement steps

A step marked "measures" ends with numbers, and the orchestrator records
them in the "Measured" section of the requirements document (design
D21.7) in the step's commit. Its rules:

- Release tree of the backend, wall clock, through
  `scripts/shader_start_bench.py` (design D21.1). Five runs per case; the
  record holds the median and the spread.
- No build and no other editor runs on the machine during a timing run:
  a measuring step is never run beside another coder.
- Vulkan numbers come from the session's machine. Metal 4 numbers come
  from a macOS session (steps 22 - 24); until they exist, a decision that
  a measurement makes per backend is made for Vulkan and the Metal 4
  default stays `specialized_only`.
- The decision each result makes is stated in the design section the step
  names (D21.3 - D21.6); the coder applies it and reports the table and
  the decision taken. A result outside the outcomes listed there goes to
  the user as an open decision with a recommendation.

## Steps

### Part A: measure today

2. **`scripts/shader_start_bench.py`.** The harness of D21.1 for today's
   editor (the path argument arrives with step 11), with `--key-census`:
   from a cold run at trace level it reads the `Shader_variant_cache miss
   key` blocks and prints, per candidate axis and per conversion group of
   Part C, how many distinct keys remain when the group's axes and the
   varying axes are removed from the text. Precedent:
   `scripts/worker_executors_bench.py`. Adds its paragraph to
   `doc/testing.md`. Verify: one cold and one warm run of the default
   scene produce the JSON and the table line. Model: sonnet.
3. **Baseline (measures R22, M1 part one).** Cold and warm, default scene
   and Bistro (opened by a `--commands` startup script), Vulkan; the key
   census of both scenes; each candidate axis of M1 read against the
   interface rule of R2 in the shader sources. Records the R22 breakdown,
   the classification table and the order of steps 14 - 18. A group whose
   census shows no reduction and whose axes no material or preset edit
   changes is struck from Part C. Model: opus (reads the shader sources).
3a. **Parallel startup compiles (measures R22 again).** The two passes of
   D16.1 under today's path: `prewarm_all()` collects the distinct keys
   it would `get()`, builds them with `erhe::task::for_each_index()` on
   the foreground executor, then runs its walk and finds every variant
   built. (b) The startup programs of `renderers/programs.cpp` compile
   their stages in parallel the same way (the commented-out Taskflow
   there). First confirm that glslang compiles and links on several
   threads at once (process init, per-thread state) and that
   `Spirv_cache` stores from several threads; fix what does not hold.
   Verify: cold and warm bench runs of the default scene and Bistro show
   the same `Startup builds:` counts as step 3 and the new start times;
   `get_shader_variants` lists the same keys; the validation layer is
   quiet. Records the new R22 breakdown beside step 3's; later
   measurements compare against it. Model: opus.
4. **R30 target ruling (user).** The orchestrator presents the step 3
   table and proposes, per backend and scene: cold start on
   `generic_then_specialized` within 1.5 times the warm start of
   `specialized_only`. The user's ruling is recorded under R30. Parts B
   and C proceed without it; step 26 needs it.

### Part B: two paths with identical shaders

Every candidate axis is still `compile_time` here (design D0.1), so a
generic shader equals its specialized variant and the image checks pass
by construction. The editor's default path stays `specialized_only` until
step 19.

5. **Axis table and generic key.** D2, D3, D4.1 - D4.3, D5.6 (packing
   functions over an empty run-time set). Touches `shader_key.{hpp,cpp}`
   and every expansion of the two X-macro lists. Verify:
   `erhe_scene_renderer_tests --gtest_filter=Shader_axis.*`; the editor
   starts and `Shader_variant_cache miss` counts equal the step 3 run's.
   Model: sonnet.
6. **`Shader_variant_queue`.** D10.2 - D10.5 as a class without a device.
   New files. Verify: `erhe_scene_renderer_tests
   --gtest_filter=Shader_variant_queue.*`. Model: sonnet.
7. **Graphics hooks.** (a) `IRender_pipeline_observer`, the device's
   observer list, `Base_render_pipeline::create_pipeline_like()` (D12.1,
   D12.3). (b) `Shader_monitor::add_watch()` (D14.2) and
   `Device::has_persistent_pipeline_data()` (D16.5). Verify:
   `erhe_graphics_gpu_tests --gtest_filter=Render_pipeline_observer.*`
   (a created variant is observed once; `create_pipeline_like()` returns
   the object `get_pipeline_for()` then finds) and
   `erhe_graphics_tests --gtest_filter=Shader_monitor_watch.*`.
   Model: sonnet.
8. **The cache's two paths.** D8, D9, D11 (pace input taken, rule of
   D11.4 behind a switch), D12.2 - D12.4, D13, D18, D19.1, D19.3. Touches
   `shader_variant_cache.{hpp,cpp}`, new `shader_variant_build.cpp`.
   Verify: `erhe_scene_renderer_gpu_tests
   --gtest_filter=Shader_variant_paths.*` (D22.3). Model: opus.
9. **Draw paths.** D8.6, D9.3, D10.1: `Draw_list_scene` resolutions,
   release sites, listener, draw stamps; the bucket path, the shadow and
   ID renderers checked against D8.4. Verify: the `Shader_variant_paths`
   case that draws a draw list across a switch. Model: opus.
10. **Hot reload.** D14. Verify: `Shader_variant_paths.stale_*` (a watch
    callback discards a build in flight and re-queues a published entry;
    the retired object stays allocated). Model: opus.

**Review 1** (Fable, medium) on steps 5 - 10 as one diff: thread and
phase of every access to an entry, the frame boundary step against R9
and `AGENTS.md` "No update each frame patterns", allocation in the
per-frame paths (D8.7), lifetime of uses and retired objects.

11. **Editor service and the path setting.** D15, D16.1 (the collect pass
    of step 3a gathers generic keys), D16.2, D16.4,
    D20; `prewarm.cpp` as the need walk with the parallel build pass
    (R23); `kick_frame()` and shutdown wiring; `shader_variant_path` in
    the settings, its UI row and `set_graphics_settings`; the bench
    script's `--path`. Verify: a headless run on each path reaches frame
    12 and, on `generic_then_specialized`, logs the drain line with
    `failed` 0; `get_async_status` shows the owner. Model: opus.
12. **Observation.** D19.2, D19.4, `get_shader_variants`, the window
    columns. Verify: `mcp_server_tests
    --gtest_filter=*Shader_variants*` (D22.4). Model: sonnet.
13. **`scripts/shader_variant_verify.py`.** D22.2, every group, with the
    test scenes of `--only-images` covering the candidate axes of the
    step 3 table (the coverage check passes vacuously while no axis is
    run-time; the scenes exist for Part C). Adds its section to
    `doc/testing.md`. Verify: each `--only-<group>` once. Model: sonnet
    for the script; a group that fails on the editor's side goes back to
    the step that owns the behavior.

### Part C: run-time axes

One step per conversion group, in the order step 3 recorded; the list
below is the order before that ruling. Each step converts every use of
its axes to the two forms (D4), sets their class (D2.1), extends the data
path where the group is the first of its record (D5), applies D6 to its
fetches, and measures M1 part two (D21.3). Verify, for each:
`shader_variant_verify.py --only-images`, `erhe_scene_renderer_tests
--gtest_filter=Shader_axis.*`, the GPU test cases of the changed variants
(`Layer_height_blend_gpu_test.*` for step 16), and the bench table. Model:
opus.

14. **Data path and material texture axes.** D5.1 - D5.5 (primitive
    record words, the flat varying), D6; the bound sampler axes, their
    texgen modes, `IDENTITY_TEXTURE_TRANSFORM`,
    `NORMAL_TEXTURE_ENCODING`.
15. **Material model axes.** `BXDF_MODEL`, the blending mode within a
    pass kind, circular brushed metal and its texgen mode, specular
    anti-aliasing.

**Review 2** (Fable, medium) on steps 11 - 15: the GLSL convention as
applied (D4.4 - D4.6, D6), the record layouts (D5,
`doc/erhe/gpu_coding_rules.md`), the M1 numbers against the decisions
taken, the verify script's coverage rule.

16. **Material surface axes.** Detail blend, its texture, noise and noise
    space; layer materials, height blend, wetness; macro variation.
17. **Environment axes.** D5.3, D5.4, D4.7: the light counts,
    `LIGHT_SHADING_CLUSTERED`, shadow filter, bias, technique and depth
    bits, `USE_SHADOW_TINT`, `USE_DDGI`, `USE_LIGHTMAP`,
    `SOLID_WIREFRAME`. Also verify: `shadow_verify.py` groups of the
    changed filter and technique values.
18. **Mesh axes.** D7: `WORLD_SPACE_VERTICES`, `USE_WIND`. Also verify:
    `erhe_scene_renderer_gpu_tests
    --gtest_filter=Clip_position_identity.*`.
19. **Concurrency, switch limit and the default path (measures M3).**
    The sweep of D21.5; sets `shader_variant_build_count`,
    `shader_variant_switch_limit`, keeps or removes the pace rule, and
    makes `generic_then_specialized` the default on Vulkan. Verify:
    `shader_variant_verify.py --only-switch --only-edit --only-reload`
    on the default configuration. Model: opus.

**Review 3** (Fable, medium) on steps 16 - 19: R26 and D7, the
environment words in every pass that binds a light block, R18 as
measured, what the default flip changes for `src/example`, `hello_swap`,
`hextiles` and `bfxr` (S5).

### Part D: warm start, pipeline bringup, persistence

Steps 20 and 21 touch disjoint code (the editor service and prewarm; the
Vulkan backend) and may be built in parallel worktrees; each measures
alone.

20. **Warm start and init-time pipelines (measures M2, M4 D23.1).** (a)
    `is_cached()`, `cached_first`, the `shader_variants.warm_start`
    default (D16.5, D21.4). (b) Init-time pipelines of the generic
    shaders (D16.3) and their default (D21.6). Model: opus.
21. **Vulkan bringup techniques (measures M4).** One part per technique,
    each adopted or reverted by D21.6: (a) extended dynamic state
    (D23.2); (b) graphics pipeline libraries (D23.3); (c) shader objects
    (D23.4), built only when (a) is adopted; (d) the format survey
    (D23.5). Verify per part: `erhe_graphics_gpu_tests` cases of the
    changed pipeline state, `shader_variant_verify.py --only-images
    --only-switch`, the bench table. Model: opus.
22. **Metal 4 baseline and defaults (macOS session; measures R22, M1,
    M2, M3 on Metal 4).** Steps 1 - 3's measurements and the per-group
    M1 numbers on the Metal 4 tree; sets the Metal 4 defaults of the
    path, the warm start strategy, the build count and the switch limit.
    Model: opus.
23. **Metal 4 archive generations (macOS session).** D17.2 - D17.4.
    Verify: `erhe_graphics_tests
    --gtest_filter=Metal4_pipeline_archive*`; three runs (`generic_only`,
    a run ended before the drain, a full run) with the startup summary
    line's "from archive" count not falling. Model: opus.
24. **Metal 4 bringup techniques (macOS session; measures M4).** D23.6.
    Model: opus.

**Review 4** (Fable, medium) on steps 20 - 24 and on the series as one
diff (`git diff <first commit>^..HEAD`), before the final pass.

25. **User test (windowed, Debug build).** See "User test".
26. **Final pass.** The R21 table per backend, path and scene, checked
    against the R30 targets; the gates of "Final pass gates"; the
    current documents brought up to date and this plan reduced to what
    remains. Model: opus.

## Harness

- Orchestrator: the interactive session (Opus, medium effort). It reads
  this document and the design once, writes one brief per commit that
  cites the D-numbers of the step instead of restating them, reviews
  every diff itself and commits. It records the numbers of a measuring
  step in the requirements document and removes the done step here.
- Coders (`doc/agents/orchestration_harness.md` "Roles"): the model each
  step names. `sonnet`: steps 1, 2, 5, 6, 7, 12, 13. `opus`: steps 3, 3a, 8,
  9, 10, 11, 14 - 24, 26. A sonnet step whose coder reports a design
  question it could not settle from the design goes back as an opus
  brief; the orchestrator does not answer it by reading the sources
  itself.
- Scouts: `haiku` for locations (every expansion of the X-macro lists,
  the sites that drop draw-list resolutions, the callers of
  `get_pipeline_for()`), `sonnet` for a summary (how `Primitive_buffer`
  writes key-derived fields, what `kick_frame()` guarantees). The
  orchestrator asks a scout before writing the briefs of steps 8, 9, 11
  and 14, and reads no source file for them.
- Reviews: Fable at medium effort at the four points marked Review 1 - 4,
  each given the commit range and the design sections named there, not
  the orchestrator's opinion of the diff. Its findings are confirmed by a
  test or a run before they are acted on; fixes go to an opus coder as
  one brief per finding group and are verified by the checks of the
  steps they touch.
- Parallel worktrees (`doc/agents/orchestration_harness.md` "Parallel
  coders"), at most two coders: steps 5 and 7; steps 6 and 7; steps 12
  and 13; steps 20 and 21. The orchestrator writes the `CHANGELOG.md`
  and `mcp_tools.json` lines of parallel steps at integration. Part C
  is serial: every group edits `standard.frag` and `shader_key.hpp`. A
  measuring step waits until the other worktree is idle ("Measurement
  steps").
- Token use: a coder's report carries the bench table and the decision
  taken, never the JSON or the log; a failing image check reports the
  scene, the pixel count and the largest difference, and the orchestrator
  opens an image only to settle a review question. The Vulkan validation
  layer is on in every Debug verification run, and a validation message
  fails the step.
- Steps for the user: 4 (ruling) and 25 (windowed test). Steps for a
  macOS session: 22 - 24. Everything else runs on the session's machine.

## Final pass gates

Run once, in step 26, on the Debug trees of Vulkan and OpenGL and on the
Release tree for the timings (`doc/agents/orchestration_harness.md`
"Build trees and the final pass"):

- `erhe_scene_renderer_tests`, `erhe_scene_renderer_gpu_tests`,
  `erhe_graphics_tests`, `erhe_graphics_gpu_tests`;
- `scripts/shader_variant_verify.py` (full), `scripts/shadow_verify.py`,
  `scripts/detail_blend_verify.py`, `scripts/shader_fp16_verify.py`,
  `scripts/terrain_verify.py`, `scripts/foliage_wind_verify.py`;
- `ctest -C Debug -L editor -j1` and `ctest -j <n> -LE "gpu|editor"`;
- `src/example`, `src/hello_swap`, `src/hextiles` and `src/bfxr` build and
  `src/example` renders its frame on `specialized_only`;
- the OpenGL editor starts and draws on `specialized_only` (S3);
- `py -3 scripts/check_doc_links.py` and `py -3
  scripts/check_source_rules.py`.

## User test

Build the windowed Debug editor on Vulkan, remove `spirv_cache/` and
`pipeline_cache/`, reset `config/editor/desktop_windows.json` and
`editor_settings.json`, launch it for the user
(`doc/agents/editor_runs.md` "Handing the editor to the user") and ask
for these checks:

1. The first start shows the scene sooner than the build before this
   work, and the image does not visibly change while the status of the
   Shader Variants window counts down to drained.
2. Orbiting the camera during that time stays fluent.
3. Assigning a texture to a material, switching its BxDF model and
   changing a graphics preset value (shadow filter) each take effect at
   once, with no hitch.
4. A shader debug mode selected in a viewport appears at once.
5. A saved edit of `res/shaders/standard.frag` shows on the next frame.
6. The second start is at least as fast as the first.
7. The graphics settings' Shader Variant Path row: `generic_only` and
   `specialized_only` each keep the image.
