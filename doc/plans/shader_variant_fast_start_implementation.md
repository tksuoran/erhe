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

### Part B: two paths with identical shaders

Every candidate axis is still `compile_time` here (design D0.1), so a
generic shader equals its specialized variant and the image checks pass
by construction. The editor's default path stays `specialized_only` until
step 19.

13. **`scripts/shader_variant_verify.py`.** D22.2, every group, with the
    test scenes of `--only-images` covering the candidate axes of the
    step 3 table (the coverage check passes vacuously while no axis is
    run-time; the scenes exist for Part C). Adds its section to
    `doc/testing.md`. Verify: each `--only-<group>` once. Model: sonnet
    for the script; a group that fails on the editor's side goes back to
    the step that owns the behavior.

### Part C: after Review 2

Review 2 (on steps 11 - 15) found the generic path saving 0.27 s on the
default scene cold and nothing on Bistro or warm, with serial render
pipeline creation and the startup compute programs as the remaining
costs. The orchestrator's ruling (2026-12-27, for user review): pipeline
work comes first; axis conversion continues only where a measurement
shows a gain; steps 16 (mesh axes), 20a (warm start strategy; the warm
paths are equal) and 21c (shader objects) are cut.

15a. **Review 2 fixes.** (1) A draw list keeps the error shader after a
    failed synchronous build is fixed: `fail_specialized()` and the
    `failed` early-out return the entry with null stages, and the stale
    `failed` case of an entry without a generic shader sends `dropped`;
    a `Shader_variant_paths` case holds a draw-list resolution across the
    fix. (3) The requirements and design describe what is built: R1, R10,
    R11 (scene-walk and singleton keys have no stand-in, stated as a
    choice), D0.4, D5.1, D5.3, D8.4, D16 (the scene walk,
    `Shader_variant_collect_mode`). (4) The verify script's coverage
    counts only entries drawn through a generic shader by the compared
    render. (5) Id-buffer, selection-mask and tint-map comparisons of
    alpha-test, screen-door and blended materials on both paths. (6) The
    alpha-tested class stays compile-time in color keys too, if the bench
    shows no start time lost (opaque and translucent generic shaders keep
    early depth); R19 becomes a bound relative to `specialized_only`. (7)
    The singleton conversion leaves the init walk (no measured gain; it
    removes the stand-in of 37 keys); the scene walk keeps
    `specialized_keys`. (8) The nits. Question 1: the light block's two
    force words become padding. Model: opus.
15b. **Attribute the `specialized_only` drift.** Bistro warm went from
    2.38 s (step 3b) to 2.54 s (step 15) with ranges apart. One
    interleaved bench invocation of the step 3b commit against HEAD,
    Bistro and the default scene, warm and cold, `specialized_only`;
    bisect if it reproduces, and fix the cause (candidates: the scene
    walk, the `last_write_time` calls per source lookup and per
    dependency, the three define forms per axis). Model: opus.
20b. **Parallel first-draw render pipelines.** The walk's build pass, at
    init and at scene open, on both paths, also creates in parallel the
    render pipelines the first draw will look up, with their exact states
    (the earlier guessed warmup made 18 unused pipelines; D12,
    `create_pipeline_like()`). Expected: about -0.3 s default cold, -0.8
    to -1.0 s Bistro cold, and Bistro's 1.0 - 1.2 s first-draw frame
    gone. Verify: the bench table; render pipelines at first draw near 0;
    `shader_variant_verify.py --only-images --only-switch`. Model: opus.
20c. **Compute programs the first frame does not use build in the
    background.** DDGI, radiance cascades, ray trace, lightmap baker: built
    on the background executor, their users waiting for them at first use
    (no per-frame poll). Expected up to -0.4 to -0.5 s cold on both
    scenes. Verify: the bench table; each feature's verify group once.
    Model: opus.
19. **Concurrency, switch limit and the default path (measures M3).**
    The sweep of D21.5; sets `shader_variant_build_count`,
    `shader_variant_switch_limit`, keeps or removes the pace rule, and
    makes `generic_then_specialized` the default on Vulkan if it is
    faster than `specialized_only` against the step 3b baseline. Also
    brings down the 5.2 s drain. Step 11 left the pace measure (D20.3)
    unbuilt (every frame passes `within_budget`) and the build
    concurrency at half the background executor's workers; this step
    builds the measure if the rule stays. The bench's
    `--draw-lists on|off` selects the renderer. Verify:
    `shader_variant_verify.py --only-switch --only-edit --only-reload`
    on the default configuration. Model: opus.
19a. **Edit hitch, deciding steps 17 and 18.** One `--edit` bench run
    measures the frame that assigns a texture (a new generic key built
    synchronously). Step 17 (material texture axes: the bound sampler
    axes, their texgen modes, `IDENTITY_TEXTURE_TRANSFORM`,
    `NORMAL_TEXTURE_ENCODING`) is done only if that frame exceeds the R18
    budget, and step 18 (material surface axes: detail blend, its
    texture, noise and noise space; layer materials, height blend,
    wetness; macro variation) only if it still does after 17. Each as
    Part C was: two forms (D4), class (D2.1), D6 fetches, M1 part two
    (D21.3), `--only-images`, `Shader_axis.*`,
    `Layer_height_blend_gpu_test.*` for 18. Model: opus.

**Review 3** (Fable, medium) on steps 15a - 19a: R18 as measured, the
pipeline states of 20b against the draws, what the default flip changes
for `src/example`, `hello_swap`, `hextiles` and `bfxr` (S5).

### Part D: pipeline bringup techniques, Metal 4

21. **Vulkan bringup techniques (measures M4).** (d) The format survey
    (D23.5) first; then (a) extended dynamic state (D23.2) only if the
    survey shows pipelines differing by dynamic state alone; (b)
    graphics pipeline libraries (D23.3) only if more than about 0.2 s of
    pipeline creation remains after 20b. Each adopted or reverted by
    D21.6. Verify per part: `erhe_graphics_gpu_tests` cases of the
    changed pipeline state, `shader_variant_verify.py --only-images
    --only-switch`, the bench table. Model: opus.
22. **Metal 4 baseline and defaults (macOS session; measures R22, M1,
    M2, M3 on Metal 4).** First measures whether pipeline creation
    dominates there too; then steps 1 - 3's measurements and the
    per-group M1 numbers on the Metal 4 tree; sets the Metal 4 defaults
    of the path, the build count and the switch limit. Model: opus.
23. **Metal 4 archive generations (macOS session).** D17.2 - D17.4.
    Verify: `erhe_graphics_tests
    --gtest_filter=Metal4_pipeline_archive*`; three runs (`generic_only`,
    a run ended before the drain, a full run) with the startup summary
    line's "from archive" count not falling. Model: opus.
24. **Metal 4 bringup techniques (macOS session; measures M4).** D23.6.
    Model: opus.

**Review 4** (Fable, medium) on steps 20b - 24 and on the series as one
diff (`git diff <first commit>^..HEAD`), before the final pass.

25. **User test (windowed, Debug build).** See "User test".
26. **Final pass.** The R21 table per backend, path and scene, checked
    against the step 3 baseline (R30); the gates of "Final pass gates"; the
    current documents brought up to date and this plan reduced to what
    remains. Model: opus.

## Harness

- Orchestrator: the interactive session (Opus, medium effort). It reads
  this document and the design once, writes one brief per commit that
  cites the D-numbers of the step instead of restating them, reviews
  every diff itself and commits. It records the numbers of a measuring
  step in the requirements document and removes the done step here.
- Coders (`doc/agents/orchestration_harness.md` "Roles"): the model each
  step names. `sonnet`: steps 1, 2, 5, 6, 7, 12, 13. `opus`: steps 3, 3a, 3b, 8,
  9, 10, 11, 14 - 24 (with 15a, 15b, 19a, 20b, 20c), 26. A sonnet step whose coder reports a design
  question it could not settle from the design goes back as an opus
  brief; the orchestrator does not answer it by reading the sources
  itself.
- Scouts: `haiku` for locations (every expansion of the X-macro lists,
  the sites that drop draw-list resolutions, the callers of
  `get_pipeline_for()`), `sonnet` for a summary (how `Primitive_buffer`
  writes key-derived fields, what `kick_frame()` guarantees). The
  orchestrator asks a scout before writing the briefs of steps 8, 9, 11
  and 15, and reads no source file for them.
- Reviews: Fable at medium effort at the four points marked Review 1 - 4,
  each given the commit range and the design sections named there, not
  the orchestrator's opinion of the diff. Its findings are confirmed by a
  test or a run before they are acted on; fixes go to an opus coder as
  one brief per finding group and are verified by the checks of the
  steps they touch.
- Parallel worktrees (`doc/agents/orchestration_harness.md` "Parallel
  coders"), at most two coders: steps 5 and 7; steps 6 and 7; steps 12
  and 13; steps 20c and 21. The orchestrator writes the `CHANGELOG.md`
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
- Step for the user: 25 (windowed test). Steps for a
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
  scripts/check_source_rules.py`;
- an ASAN tree run of the editor's startup and shutdown and of the sample
  programs (`Base_render_pipeline` notifies its device on destruction;
  Review 1 finding 5) and a TSan run of the pipelined editor on
  `generic_then_specialized` with a material preview open.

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
