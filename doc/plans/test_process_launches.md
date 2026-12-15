# Faster tests

Status: in progress

Tests and verify scripts spent most of their time starting processes,
waiting for frames and repeating work. Steps 1 - 5 (ctest) and the first
round of "less work per test" are built; the rest continues at "Next". How
it works now is in `doc/testing.md` "Suites", "What a test costs", "CI" and
"Running", and `doc/agents/editor_runs.md` "Headless runs".

## Measurements (Linux, Debug clang tree, RTX 5070 laptop, 2026-12-12)

| Run | At the start | After fewer launches | After less work per test |
| --- | ---: | ---: | ---: |
| whole `ctest -j 12` | 1840 s | 384 s | 230 s |
| deviceless set | 1161 s | 65 s | 52 s |
| `ctest -L editor` | 354 s | 73 - 109 s | 53 - 60 s |
| `erhe_scene_renderer_gpu_tests` | | 84 s | 40 s |
| `erhe_voxel_gpu_tests` | | 33 s | 8 s |
| `editor_level_tests`, CPU | | 340 s | 210 s |
| `texture_graph_smoke_test.py` | 130 s | 49 s | |
| `prepared_asset_verify.py --only-graph-textures` | 89 s | 34 s | |
| `prepared_asset_verify.py` | not measured | 174 s | |
| `level_tools_verify.py` | not measured | 609 s | 441 s; 277 s on 2026-12-14 |
| `level_tools_verify.py --jobs 3` | | | 152 s; 122 s on 2026-12-14 |

The same on 2026-12-14, before and after the round of that day: whole
`ctest -j 12` 221 s -> 122 s, deviceless set 52 s -> 46 s, `ctest -L gpu`
58 s -> 51 s, `erhe_frame_pacing_tests` 76 s -> 4 s of CPU time.

A Release tree (clang, tests on) on the same machine, 2026-12-12:

| Run | Debug | Release |
| --- | ---: | ---: |
| whole `ctest -j 12` | 230 s | 98 s |
| deviceless set | 52 s | 8 s |
| `ctest -L gpu` alone | | 26 s |
| `level_tools_verify.py --jobs 3` | 152 - 160 s | 67 s |
| `level_tools_verify.py` | 441 s (before the window layout) | 171 s |
| `curve_verify.py` | | 21 s |
| `prepared_asset_verify.py` | 174 s | 116 s |
| `texture_graph_smoke_test.py` | 40 s | 18 s |

The GPU suites take 26 s alone and 67 s inside `ctest -j 12`, beside the
deviceless set. The three scripts below `level_tools_verify.py` take no
`--cwd`; they ran in a scratch working directory through a wrapper that
sets `prepared_asset_verify.REPO_ROOT` and `LOG_PATH` (now `--cwd`).

"At the start" of the whole `ctest` is one process per case, of the others a
windowed editor paced to a 60 Hz display. What brought the time down in the
second column: one process per suite or shard; `--headless` (a start to
frame 12 takes 1.5 s, windowed 2.5 s); no frame pacing (an MCP call 1.6 ms,
paced 17 ms); the repository's shader caches in scratch working directories
(a cold start takes 14 s). The deviceless set is flat from `-j 12` on (24
threads, the laptop's power limit).

Timings are measured with nothing else running, no compiler either (user,
2026-12-12).

## Less work per test (2026-12-12)

The user: "tests still take way too long and I think reason is we test too
much"; "near identical tests such as level kit variants are suspect";
"focus on the tests that take most time". What was found, largest first,
each by a count or a debugger sample and not by reading:

- Text glTF saves: `level_tools_verify.py` waited about 180 s on 25 saves.
  A `.gltf` save of three pieces took 2.97 s, a `.glb` one 0.17 s:
  `fastgltf::prettyPrintJson` inserted into the text in place. Fixed in the
  fork (tag `erhe-2026-12-12`; draft pull request spnda/fastgltf#184).
- `Sdf_shadow.matches_mesh` (49 s): the bounding sphere of one 33 153 point
  sphere mesh, built eight times. Built once: 7 s.
- `Mcp_test.scene_close_and_reset_with_mesh_operations_and_import_in_flight`
  failed every run after 46 s; with three chained subdivisions it passes in
  21 s.
- Kit shape tests: 66 700 generated meshes for 36 300 distinct value sets.
  The corner sweeps were all 2^N combinations in 14 copied helpers, and a
  check that reads the mesh generated it twice. One shared sweep of 2N + 2
  corners, one generation per check, one detail sweep, a smaller dune grid,
  8 random value sets per shape.
- `Sdf_grid_function` box cases (77 s): 4 million lattice samples per case
  and an 8x finer variant beside the 4x one. Now 4.4 s.
- `Sdf_grid_glsl.value_type_table` (25 s): a measurement, now a
  `DISABLED_` case.
- Death tests: each expected death waited over a second for the crash
  reporter's core dump. `erhe_disable_core_dumps()`: the terrain death
  cases 23 s -> 4 s.

Editors side by side (`level_tools_verify.py --jobs 3`, 196 s; user,
2026-12-12: "We need to get it down to 200 seconds or less", "Three editors
in parallel might be a good choice"). What decides the gain:

- The editors share one GPU, which serves their frames in turn. An idle
  editor at the Medium preset answers an MCP call in 1.45 ms alone, 4.41 ms
  beside two others and 8.83 ms beside five: at that preset more editors
  give no more frames. With one shadow mapped light per light type and no
  MSAA a call takes 1.2 ms alone and 2.5 ms beside two others. An editor on
  the Intel GPU runs beside them undisturbed, at 7.9 ms a call.
- GPU memory: 2.7 GB an editor at Medium (1.4 GB of it shadow maps for two
  viewports), 1.7 GB with one shadow mapped light per type; the fourth
  editor at Medium failed with `VK_ERROR_OUT_OF_DEVICE_MEMORY` on the 12 GB
  card.
- Each editor keeps about three cores busy, also when idle; six editors
  were slower than three and timed out MCP calls.
- The groups depend on their order: "Level Kit window foliage brush" fails
  after "anchor snap" in the same editor unless the groups between them
  ran (the hover does not follow the second pointer move; what anchor snap
  leaves behind is not in `editor_state()` and not found yet). A job
  therefore runs a consecutive range of the full run's order.
- A smaller editor window lowers the GPU time of a frame further (1536 x
  960: 1.8 ms a call beside two others). The checks did not hold there
  while windows floated over the viewport; since the script docks each
  group's windows (user, 2026-12-12: "only open the imgui windows needed by
  each test ... do not use any floating imgui windows"; `doc/testing.md`
  "Verify scripts") all 2545 checks pass at both sizes, 160 s at 2304 x
  1440 and 152 s at 1536 x 960 with three jobs, and the jobs run at the
  smaller size.

`level_tools_verify.py` again (2026-12-14, 375 s -> 277 s serial, the same
checks):

- Four waits never held and cost their whole 10 s each, and the checks after
  them passed all the same: two aimed at a point behind a piece placed
  before, two undid rotate steps in the wrong direction. A wait that gives up
  now prints a `NOTE:` line with its callers and the last state it read.
- `get_transform_handles` fell back to its 6561 ray grid (1 s) for a plane
  handle another handle covers: more analytic points per plane, and
  `handle_values` searches for the handle a drag needs alone.
- `level_get_kits` generates every shape's mesh for its bounds (240 ms): the
  catalog is read once per pair of level lengths (`get_kits()`), and the
  brush counters with `shapes: []`.

The unit tests again (2026-12-14), each found with a stack sampler:

- `Sample_window::quantile()` of the frame pacer sorted its window on every
  call, 88 % of `erhe_frame_pacing_tests`; the window is kept sorted.
- `optimal_enclosing_sphere()` was quadratic for points on a sphere.
- `std::complex` operators in the terrain Fourier transform and `glm::uvec4`
  operators in `sdf_hash()`: the same arithmetic on scalars, the same bits,
  2 to 3 times faster without optimization.
- The shadow GPU fixture loaded its shader variants for every case; the cases
  of a suite share them.
- Whole `ctest`: the GPU and editor tests were `RUN_SERIAL`, so the deviceless
  set waited for them, and the GPU tests ran beside two idle test editors,
  which made them twice as slow.

The mesh optimizer (2026-12-14): every mesh build measured ACMR, overdraw and
fetch bytes before and after the optimization for one log line;
`meshopt_analyzeOverdraw()` rasterizes the mesh, a quarter of the main thread
while a script creates small shapes. Measured now only while
`erhe.primitive.primitive` logs at debug. With it, in two scripts:
`sdf_function_verify` fed each function node's mesh chain through three more
evaluations while it checked the node's edit, undo and redo (nodes group 31 s
-> 8.5 s), and the terrain `follow` group made 2000 boxes with 2000 meshes
where one brush serves (36 s -> 7 s).

Considered and not done:

- Fewer cycles in
  `Mcp_test.scene_close_and_reset_with_mesh_operations_and_import_in_flight`:
  it takes 2.8 s of the 36 s of `mcp_server_tests` (2026-12-15, Debug), and
  its 8 cycles run each of the four combinations of close or reset and import
  loading or published twice, to expose races. Beside `ctest -j 12` of the
  deviceless set it takes about 10 s: its 1200 calls of one frame each slow
  down with the CPU, as every editor test does.
- Async MCP calls with handles (user, 2026-12-12). `level_tools_verify.py`
  makes about 60 000 calls of one frame each (4.5 ms in its scenes); the
  waits that remain wait for frames or for work, which handles do not
  shorten. Serving several queued read-only calls in one frame would.
- Batching `Mcp_test` cases: their median is 0.1 s, the 108 other cases
  take 26 s together.

## Next

1. Automated runs use the committed configuration, not the user's edited
   files (user, 2026-12-12). The window state is done: `ERHE_DEFAULT_LAYOUT=1`
   leaves out the layout `.ini` files and `desktop_windows.json`
   (`doc/agents/editor_runs.md`). `editor_settings.json` and
   `graphics_presets.json` are still the working copy's; leaving them out is
   future work (user, 2026-12-12), and no failure is known from them.
3. For the user to decide:
   running verify scripts side by side (they share `logs/log.txt` and
   `cache/` per working directory, and the GPU), and leaving out the display
   refresh calibration (0.6 s per windowed start) when pacing is off at
   start, which would take the measured refresh period from the observer mode.

4. The docked window layout (`scripts/verify_window_layout.py`) and `--cwd` /
   `--jobs` (`scripts/verify_jobs.py`) are in `level_tools_verify.py` and
   `terrain_verify.py`, the jobs also in `material_maker_import_verify.py`.
   The longest scripts without them are `prepared_asset_verify.py`,
   `rc_texel_verify.py`, `skeleton_editing_verify.py` and
   `texture_graph_smoke_test.py`; `ctest -L editor` and the GPU suites share
   the GPU with them.
6. `level_tools_verify.py` serial (277 s; `--timings` prints the tables) is
   flat: its waits are `wait_idle` (4749 calls of three frames, 45 s), the
   rest is the editor's own work. A `wait_idle` of two frames would save about
   15 s serial; which checks need the third frame is not known.
7. The kit shape tests are what is left of the deviceless set
   (`editor_level_tests`, 210 of about 500 s of CPU time). A profile of them
   is flat: mesh generation and `check_kit_mesh()` without optimization.
   Less of it needs fewer value sets.
10. Measured on 2026-12-14 (`verify_timings.py`, Debug): `navigation_verify`
   7 s, `mesh_modeling_verify` 12 s, `curve_verify` 35 s,
   `foliage_wind_verify` 36 s, `sdf_function_verify` 49 s (79 s before "The
   mesh optimizer" above), `character_verify` 65 s, `texture_graph_smoke_test`
   68 s, `texture_graph_node_verify` 68 s, `material_maker_import_verify`
   160 s (149 s of it the equivalence of 34 files), `terrain_verify` 242 s.
   Of the terrain script the largest groups are `uv` 48 s (three isotropic
   solves of 6 s on one thread), `save` 33 s, `resample` 30 s, `sculpt` 22 s
   and `regions` 21 s.
   The gain of the terrain chunks'
   worker builds in Release is not measured.
   Also measured: `detail_blend_verify` 16 s, `shadow_tint_verify` 8 s,
   `geometry_edit_node_order_verify` 3 s, `geometry_nodes_smoke_test` 39 s.
   `content_draws_verify` 4 s, `overdraw_verify` 8 s, `scene_roundtrip_verify`
   6 s, `ik_effector_orientation_verify` 2 s, `ik_pole_verify` 3 s,
   `joint_constraint_assets_verify` 6 s, `joint_visualization_verify` 8 s,
   `leaf_material_verify` 17 s, `skeleton_editing_verify` 83 s,
   `viewport_context_menu_verify` 8 s, `viewport_input_focus_verify` 15 s,
   `geometry_spreadsheet_verify` 21 s, `rc_texel_verify` 90 s,
   `reloadable_asset_loads_smoke_test` 5 s,
   `undo_reference_clearing_smoke_test` 10 s,
   `rotation_inspector_smoke_test` 31 s.

## Known failures

Seen in the Release pass of 2026-12-12, each the same with the Debug editor
where checked:

- `prepared_asset_verify.py` R2.5 (read-only directory fallbacks), Release,
  scratch working directory: 400 of 401. Not run with the Debug editor.

Seen on 2026-12-14 (Debug), the same before and after the shared environment:

- `shadow_verify.py` reports the same gates as FAIL in both runs; without
  `--enforce` its exit code is 0.
- `terrain_verify.py --only-resample` timed out once (2026-12-14, Debug): the
  main thread stood for 5.4 s in "tick: prepare_render" on the first frames
  after a scene was closed and another opened, with no log line between. Six
  runs of the group and 60 loops of the same close and open after it stayed
  below 40 ms there. The last reference to a closed scene can be dropped in
  that phase (`Scene_view::capture_render_view()`), so `~Scene_root` with
  the physics world's thread pool runs there; whether it was the cause is
  not known.
- `foliage_wind_verify.py --only-bounds` timed out in its first render once
  and passed in two runs after it (a cold shader cache is the likely cause).
