# Open items: Tests and verify scripts

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/testing.md`, `doc/plans/test_process_launches.md`.

## An agent can close

- `geometry_nodes_smoke_test.py --jobs 2`: `group_convert` ends with an
  IndexError in the jobs' 1536 x 960 window on an edited `config/editor`
  (developer mode on among the edits), and passes on the committed one.
- `level_tools_verify.py --only-walkable`: "under a kit layout node the Create
  menu's layout entries are disabled" fails when the script runs in a working tree
  with an edited `config/editor`, and passes from a scratch directory;
  `Level_kits::find_layout_parent_refusal` still refuses. Which setting does it is
  not traced. The check prints the entry it found.
- `kit_shape_files_verify.py` compares world bounds within 1e-5 m, less than one
  float step from 128 m on, so a large piece far out in the switch scene can fail by
  rounding (a tower at 138 m did; its sizes are ordered to stand nearer). Compare
  the bounds relative to the piece.
- Injected clicks in a windowed editor: a click at the last injected position
  sends no pointer move (`mcp_server_ui.cpp`, the `m_pointer_known` test), so it
  misses its item after the real cursor moved or left the window.
- The `ctest` editor fixture (`mcp_server_tests --start-editor`) reads the
  user's `config/editor/` of the working tree: with `attach_to_surface` on,
  `Mcp_test.mouse_drag_on_a_transform_handle_moves_the_selection` fails. Start
  it on the committed settings.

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
