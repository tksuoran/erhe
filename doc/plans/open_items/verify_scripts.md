# Open items: Tests and verify scripts

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/testing.md`, `doc/plans/test_process_launches.md`.

## An agent can close

- `geometry_nodes_smoke_test.py --jobs 2`: `group_convert` ends with an
  IndexError in the jobs' 1536 x 960 window on an edited `config/editor`
  (developer mode on among the edits), and passes on the committed one.
- `schematic_verify.py --jobs 2`: four checks (Delete of a mixed selection, a
  linked handle's hover and its drag, a drag in the plane xz) fail in the jobs'
  1536 x 960 window and pass in the full one. Split by `--only-<group>` instead.
- `level_tools_verify.py --only-walkable`: "under a kit layout node the Create
  menu's layout entries are disabled" fails when the script runs in a working tree
  with an edited `config/editor`, and passes from a scratch directory;
  `Level_kits::find_layout_parent_refusal` still refuses. Which setting does it is
  not traced. The check prints the entry it found.
- `foliage_wind_verify.py --only-picking` waits two frames for the ID readback,
  too few on a loaded machine (up to 7 of 57 samples missed, 4 allowed; Metal).
  Wait for the readback of the position instead.
- `terrain_verify.py` on macOS: the uv captures after a save and a reopen differ
  in 101 to 139 of 262144 pixels by at most 0.0036 (the saved hash is the same):
  give the comparison a limit. The hot journal check makes no journal with the
  SQLite 3.54.0 of Apple's Python, so it tests nothing there.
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
