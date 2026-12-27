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
The Review 2 fixes (step 15a) left the selection-mask comparison out: no
MCP tool reads the selection stencil, and a `render_scene_image`
`selection_outline` option reaches into the composer and the wide-line
feed. Orchestrator's ruling (2026-12-27, for user review): not scheduled;
the id-buffer and tint comparisons cover the alpha-test and screen-door
discards on both paths.
Step 20d traced the default scene's warm render pipeline time (8 ms at
step 3b, 22 - 26 ms since step 5) to the standard shaders' pipelines,
all of them pipeline cache hits; SPIR-V debug info (the embedded
preprocessed source, larger with the three define forms per axis)
explains 7 ms of it (requirements "One pipeline batch per frame").
Orchestrator's ruling (2026-12-27, for user review): not fixed now; the
options are no debug info in Release builds or emitting only the defines
a shader uses.

20j. **The remaining edit stalls.** Step 20i put texture assign on the
    stand-in (122 -> 1.9 ms) by making the five texture-bound axes
    `primitive`. Left: material set unlit (106 ms; its generic key differs
    only in `SPECULAR_ANTI_ALIASING`, zeroed for non-anisotropic keys; as
    class `environment` the draw needed a new 350 ms pipeline on the
    generic shader), shadow filter preset (126 ms, `SHADOW_FILTER`),
    cluster up (178 ms, `LIGHT_SHADING_CLUSTERED`). (1) The unlit edit: a
    generic key that keeps the pass's anti-aliasing mode whatever the
    BxDF, with the pipeline its draw needs existing. (2) Cluster up: the
    scene's generic shaders of the other light shading mode built in the
    background after the drain, if their cost is acceptable. (3) Shadow
    filter: a deliberate settings change; left as it is unless (2) gives
    a cheap general form. Model: opus.

19b. **Branching against pipeline cost after the frame batch.** The
    rulings that keep the scene walk's keys specialized (step 14b) and
    the light shading and shadow axes compile-time (step 14) were
    measured before pipelines were created in one parallel batch. (1) A
    phase breakdown of Bistro's cold start over its warm start (about
    1.0 s). (2) On `generic_then_specialized`, the scene walk with
    `generic_keys` against `specialized_keys`, interleaved. (3)
    `LIGHT_SHADING_CLUSTERED` run-time again (filter, technique and bias
    kept compile-time). Each kept only if it starts faster; user request
    of 2026-12-27 ("could we use more shader branching to reduce that
    number"). Model: opus.

**Review 3** (Fable, medium) on steps 15a - 19b and 20b - 20j: R18 as measured, the
pipeline states of 20b against the draws, what the default flip changes
for `src/example`, `hello_swap`, `hextiles` and `bfxr` (S5).

### Part D: pipeline bringup techniques, Metal 4

21. **Vulkan bringup techniques (measures M4).** (d) The format survey
    (D23.5) first; then (a) extended dynamic state (D23.2) only if the
    survey shows pipelines differing by dynamic state alone; (b)
    graphics pipeline libraries are step 20e. Each adopted or reverted by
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
  9, 10, 11, 14 - 24 (with 15a, 15b, 19a, 19b, 20b, 20c, 20d, 20e, 20f, 20g, 20h, 20i, 20j), 26. A sonnet step whose coder reports a design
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
- Step speed (user goal of 2026-12-27: an order of magnitude faster
  steps; steps 15a - 20e took 35 - 175 min each):
  - Probe first: an optimization step starts with a probe of at most 10
    minutes that bounds its gain from one run's phase breakdown or a
    throwaway prototype; under about 0.05 s of start (or the step's own
    target) it stops there and reports.
  - Bench: `--quick` (start only, cold, A/B alternating within one
    binary by settings where the change has a switch, adaptive rounds);
    a full grid only where the step's decision needs it.
  - Builds: the Release tree only inside a step; validation runs use it
    with the layer on. The Debug and sample-program builds run once per
    batch of commits, in the orchestrator's background build, and in the
    final pass. OpenGL is not built or checked until the user is
    satisfied with Vulkan startup (user ruling of 2026-12-27); the final
    pass then brings it back.
  - Verify: only the group of the behavior changed, on the Release tree.
  - Briefs: self-contained (numbers and file names given), no full read
    of the plan documents; a time box with a progress note at its middle.
    The report is a table and the decision; a step's Measured subsection
    is a short table, the prose goes to the commit message.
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
