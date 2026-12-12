# Fewer test process launches

Status: in progress

Tests and verify scripts spent most of their time starting processes and
waiting for frames. Steps 1 - 5 (ctest) are built; step 6 (verify scripts)
continues at "Next". How it works now is in `doc/testing.md` "Suites",
"CI" and "Running", and `doc/agents/editor_runs.md` "Headless runs".

## Measurements (Linux, Debug clang tree, RTX 5070 laptop, 2026-12-12)

| Run | Before | Now |
| --- | ---: | ---: |
| whole `ctest -j 12` | 1840 s | 384 s |
| deviceless set | 1161 s | 65 s |
| `ctest -L editor` | 354 s | 73 - 109 s |
| `texture_graph_smoke_test.py` | 130 s | 49 s |
| `prepared_asset_verify.py --only-graph-textures` | 89 s | 34 s |
| `prepared_asset_verify.py` | not measured | 174 s |
| `level_tools_verify.py` | not measured | 612 s |

"Before" of the whole `ctest` is one process per case, of the others a
windowed editor paced to a 60 Hz display. What brought the time down: one
process per suite or shard; `--headless` (a start to frame 12 takes 1.5 s,
windowed 2.5 s); no frame pacing (an MCP call 1.6 ms, paced 17 ms); the
repository's shader caches in scratch working directories (a cold start
takes 14 s). The deviceless set is flat from `-j 12` on (24 threads, the
laptop's power limit). `erhe_scene_renderer_gpu_tests` (82 s, of which
`Sdf_shadow.matches_mesh` 47 s) is the longest GPU suite.

Timings are measured with nothing else running, no compiler either (user,
2026-12-12).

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
     edited by the user's sessions; no failure is known from them. Ask the
     user whether an automated run leaves them out as well.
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

## Known failures (2026-12-12)

- With the user's `desktop_windows.json` (viewport 1 hidden, 3 shown) five
  `Mcp_test` cases fail, and pass with the committed file:
  `injected_pointer_click_selects_the_mesh_under_it`,
  `mouse_wheel_over_a_viewport_zooms_the_camera`,
  `mouse_drag_on_a_transform_handle_moves_the_selection`,
  `node_transform_in_component_mode_with_empty_component_selection`,
  `lattice_designation_and_binding_switch_the_gizmo_owner` (the last two
  depend on the case order, which ctest takes from earlier run times).
- `Mcp_test.scene_close_and_reset_with_mesh_operations_and_import_in_flight`:
  `open_items.md` "Editor defects found in passing".
- `texture_graph_smoke_test.py` fails 4 of 941, windowed and headless, before
  and after this work, not looked into: three `implicit-conversions` checks
  (pixel 102 where 204 is expected) and `nonfinite` (sqrt(-1) gives no NaN).
- `level_tools_verify.py` passes 2461 of 2461 headless with the committed
  configuration (`--cwd`), and stops at the connector checks with the user's.
  Of its 612 s, 177 s are the glTF export of 25 `save_scene` calls.
