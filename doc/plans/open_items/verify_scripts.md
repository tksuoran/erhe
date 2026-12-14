# Open items: Tests and verify scripts

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/testing.md`, `doc/plans/test_process_launches.md`.

## An agent can close

- **42.** Faster tests: one process per suite, headless editor runs, a first
  round of less work per test, `level_tools_verify.py --jobs 3` and its
  docked window layout are built and measured in Debug and Release, and
  automated runs leave the user's window state out; next, its "Next"
  4, 5 and 8 (`doc/plans/test_process_launches.md`).
- Deterministic clock and no time-based sleeps (AGENTS.md "Waiting for the
  editor: no time-based sleeps"; `doc/testing.md` "Verify scripts"). The
  scripts that launch the editor through `editor_build.launch_editor()` and
  `mcp_server_tests` follow the rule. These launch the editor themselves
  without `ERHE_DETERMINISTIC_CLOCK=1` and still sleep on editor waits:
  `shadow_map_cache_check.py`, `creations/common.py`, `shadow_fit_ab.py`,
  `mesh_ab_capture.py`, `physics_node_pose_gate.py`, `attr_encoding_ab.py`,
  `brush_geometry_queue_soak.py`, `usd_wg_asset_survey.py`. Scripts that
  drive an editor someone else started also sleep on editor waits:
  `test_editor_mcp.py`, `occlusion_wall_check.py`,
  `geometry_graph_zoom_harness.py`, `physics_drag_joint_sweep.py`, the `mcp_ragdoll_*.py` scripts and the creations. Wall-time measurements
  (`bistro_frame_bench.py`, `render_thread_bench.py`,
  `tracy_startup_profile.py`, `scene_load_profile.py`,
  `frame_pacing_live_gate.py`, `vk_alloc_census.py`, `idle_memory_check.py`)
  and device scripts (`quest_bench.py`, `soak_quest.py`,
  `device_loss_repro.py`) keep the wall clock; their editor waits still
  follow the rule.
- `scripts/viewport_input_focus_verify.py` fails check 6.1 (a brush dragged
  from the Hierarchy and dropped on a box adds one node): the drag never
  starts. `erhe::imgui::begin_drag_drop_source()` (`imgui_helpers.cpp`)
  requires the source item to be hovered on the frame the drag starts, and
  the script's 20-frame `mouse_drag` leaves the Hierarchy row on its first
  step, before ImGui reports a drag, so no payload is set; whether it
  starts depends on the window layout. Decide: drop the hover gate (ImGui's
  own `BeginDragDropSource` checks the active item), or keep the script's
  first drag step inside the row.
  On Linux with the default layout it passes 17 of 17 (2026-11-30).
- `scripts/viewport_input_focus_verify.py` needs `--launch`: without it
  the script attaches to whatever editor holds port 3743.
- `ctest -L editor`: `Mcp_test.undo_of_gltf_import_clears_the_animation_target`
  failed once of two runs on Linux headless (2026-11-20); not looked into.
- `Mcp_test.get_async_status_reports_background_work` failed once in a
  full `ctest -L "gpu|editor"` run on `build_xcode_vulkan` with
  KosmicKrisp (2026-12-07, mango merge): `background_idle` stayed false for
  its 60 s; it passed alone, in two runs of the `Mcp_test` group and in
  the next full run. The busy owner was not captured (no
  `--output-on-failure`).
- `Mcp_test.get_async_status_reports_background_work` times out (60 s) on
  the first `ctest -L editor` run after a shader source change in Debug:
  the shader module stats are recomputed on the cold SPIR-V cache and
  keep `background_idle` false. The second run passes.

## Needs another platform or hardware

- `editor --headless` (`doc/agents/editor_runs.md` "Headless runs") is built
  and tested on Linux Vulkan only (2026-12-12). Build the Metal, Metal 4 and
  Windows trees and run `ctest -L "gpu|editor"` there; the configure wrappers
  of the separate headless trees are gone, so a machine's old
  `*_headless` trees can be deleted.
- `scripts/scene_roundtrip_verify.py` on Windows passes its checks and
  then exits 1: its cleanup unlinks the `phase6_*.erhe_editor` files under
  `res/editor/scenes/` while the running editor still holds the stores
  open after `close_scene`, which Windows refuses (WinError 32). The files
  stay behind (gitignored).
- `Mcp_test.mouse_drag_on_a_transform_handle_moves_the_selection` fails
  with the committed config on the macOS windowed Debug tree
  `build_xcode_metal` (2026-12-05: `moved_x` 0.036, the threshold 0.05,
  mcp_server_tests.cpp:5533), at e69b16cd5 as at head. To look at: whether
  the drag or the threshold is off on that tree.

## On hold

- Optimized editor for verify script runs (user, 2026-11-17: future work,
  because of the build time). A RelWithDebInfo headless editor runs the full
  `level_tools_verify.py` in about 220 s against 290 s in Debug and
  `curve_verify.py` in about 27 s against 65 s, with the same results;
  building it from scratch takes about 5 minutes. `ERHE_VERIFY` /
  `ERHE_FATAL` stay active; `assert()` and the libraries' debug checks do
  not.
