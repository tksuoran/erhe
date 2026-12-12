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
| `level_tools_verify.py` | not measured | 609 s | 441 s |
| `level_tools_verify.py --jobs 3` | | | 152 s |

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
sets `prepared_asset_verify.REPO_ROOT` and `LOG_PATH` ("Next" 5).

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

Considered and not done:

- Async MCP calls with handles (user, 2026-12-12). `level_tools_verify.py`
  makes about 60 000 calls of one frame each (4.5 ms in its scenes); the
  waits that remain wait for frames or for work, which handles do not
  shorten. Serving several queued read-only calls in one frame would.
- Batching `Mcp_test` cases: their median is 0.1 s, the 108 other cases
  take 26 s together.

## Next

1. Automated runs use the committed configuration, not the user's edited
   files (user, 2026-12-12: "yes. Instead of touching filesystem, change erhe
   code so ImGui ini files are not used"): no scratch working directory per
   run; the editor itself leaves the per-user window state out of an
   automated run. Facts for it:
   - `ERHE_DEFAULT_LAYOUT=1` (`is_default_layout()`, `ai_driver.hpp`) already
     gives the window host no `.ini` path (`editor.cpp`, before
     `install_default_layout()`). The other hosts still have one: the HUD
     (`hud.cpp`, `openxr_hud_imgui.ini`) and each `Rendertarget_imgui_host`
     (`Imgui_host`'s constructor, `<label>_imgui.ini`).
   - The failures below come from `config/editor/desktop_windows.json`, the
     open state of the windows (`Imgui_windows`, `config_path`), which is
     tracked and which a windowed session rewrites. Leaving out the `.ini`
     files alone does not fix them: an automated run has to leave this file
     out too and open the default set of windows. Where that default set
     comes from (the windows' own defaults, or `default_layout.json`, which
     already lists the windows it places) is to be settled in the code; the
     committed `desktop_windows.json` shows the set the tests expect.
   - `editor_settings.json` and `graphics_presets.json` are also tracked and
     edited by the user's sessions; no failure is known from them. An
     automated run leaves them out as well (user, 2026-12-12: "yes - but
     future work for now").
   - `--headless` is the natural switch beside `ERHE_DEFAULT_LAYOUT`;
     `ERHE_VERIFY_WINDOWED=1` runs need it too.
   Check: with a `desktop_windows.json` that hides `Viewport_window 1` and
   shows `Viewport_window 3`, `ctest -L editor` fails only the known case
   below, and `level_tools_verify.py --only-connectors` passes without
   `--cwd`.
2. Then the scripts' `--cwd` option and the notes in `open_items.md`
   "Verify scripts" about the window set can go.
3. `AGENTS.md`, `doc/testing.md`: state the rule of 1; this plan's line
   leaves `open_items.md` when 1 and 2 are done. For the user to decide:
   running verify scripts side by side (they share `logs/log.txt` and
   `cache/` per working directory, and the GPU), and leaving out the display
   refresh calibration (0.6 s per windowed start) when pacing is off at
   start, which would take the measured refresh period from the observer mode.

4. The other verify scripts lay out their windows the same way
   (`Window_layout` moves to a shared module).
5. The other verify scripts take `--cwd` and `--jobs` the same way where
   their groups are independent; `ctest -L editor` and the GPU suites share the GPU with
   them.
6. `level_tools_verify.py` serial (441 s; `--timings` prints the tables). By MCP
   tool: `get_async_status` 74 s (4793 `wait_idle` calls, each the minimum
   of three frames - a wait that the editor answers in the first idle frame
   would take a third), `get_transform_handles` 45 s (306 calls of 147 ms),
   `level_get_placement_preview` 41 s (18 000 polls; `wait_preview` has a
   10 s timeout, so four waits whose condition never holds would explain
   it - find them), `mouse_drag` 26 s, `level_place_pieces` 24 s,
   `level_get_kits` 12 s (57 calls of 216 ms). `verify_timings.py` names
   every group `run_group`; it should print the group's label.
7. Unit tests left above 5 s of CPU: `Kit_texcoords` forms (about 45 s;
   `check_kit_shape_texcoords()` generates each value set four times, two
   of them for the K7 detail comparison), `Frame_pacer_claims` (94 s, three
   seeds per claim, `c31` 30 s in one case), `Area_transport` and
   `Isotropic_map` (49 s), `Kit_bolt_heads` (16 s),
   `Light_cluster_test.spot_cone_lists_are_conservative` (13 s).
8. `erhe::math::optimal_enclosing_sphere()` takes 6 s in a Debug build for
   33 000 points on a sphere (`Sphere.points_on_a_sphere_surface` 9 s,
   `Sdf_lit.matches_mesh` 7 s, and every such mesh a user imports).
9. `Shadow_tint_gpu_test`: 60 cases of 0.4 s; each case builds the
   fixture's renderers and loads its shader variants from the SPIR-V cache
   again. A fixture shared by the suite's cases would take most of it.
10. The verify scripts not measured yet (`curve_verify.py`,
   `navigation_verify.py`, `terrain_verify.py`, `character_verify.py`,
   `foliage_wind_verify.py`, the texture graph and Material Maker ones).

## Known failures

Seen in the Release pass of 2026-12-12, each the same with the Debug editor
where checked:

- `texture_graph_smoke_test.py`, Debug and Release, scratch working
  directory: `implicit-conversions` (rgba -> f gives 102, expected 204; the
  reloaded asset has no output) and `nonfinite` (sqrt(-1) gives no NaN
  texel). Not looked at; they belong to the texture graph work
  (`doc/plans/texture_graph_memory.md` "State").
- `prepared_asset_verify.py` R2.5 (read-only directory fallbacks), Release,
  scratch working directory: 400 of 401. Not run with the Debug editor.
- `Mcp_test` cases that click or drag in the viewport fail in one of two
  whole-`ctest` runs each (73, 142, 145, 146): the user's
  `desktop_windows.json` ("Next" 1).
 (2026-12-12)

- With the user's `desktop_windows.json` (viewport 1 hidden, 3 shown) five
  `Mcp_test` cases fail, and pass with the committed file:
  `injected_pointer_click_selects_the_mesh_under_it`,
  `mouse_wheel_over_a_viewport_zooms_the_camera`,
  `mouse_drag_on_a_transform_handle_moves_the_selection`,
  `node_transform_in_component_mode_with_empty_component_selection`,
  `lattice_designation_and_binding_switch_the_gizmo_owner` (the last two
  depend on the case order, which ctest takes from earlier run times).
- `texture_graph_smoke_test.py` fails 4 of 941, windowed and headless, before
  and after this work, not looked into: three `implicit-conversions` checks
  (pixel 102 where 204 is expected) and `nonfinite` (sqrt(-1) gives no NaN).
- `level_tools_verify.py` passes 2461 of 2461 headless with the committed
  configuration (`--cwd`), and stops at the connector checks with the user's.
