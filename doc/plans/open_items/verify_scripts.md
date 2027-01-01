# Open items: Tests and verify scripts

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/testing.md`, `doc/plans/test_process_launches.md`.

## An agent can close

- `test_editor_mcp.py --unit-only` in a Debug build with Box3D ends the editor in `test_csg_refuses_points_that_are_not_finite`:
  the node scale of 3e38 gives the collision hull a face without area and Box3D asserts (`area > 0.0f`, `b3CloneAndTransformHull`, from
  `Node_physics_system::follow_world_scale`). A scale that leaves no usable hull is to give the node no body.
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
- `save_overlap_verify.py`, "glb paint 0 - 3" fails with a Release editor on Windows (0 drags ran during the save) and passes
  in Debug (193 of 193). Supposed: the glb save ends before the two drags fit; `--nodes` makes it longer (not tried).
- `Mcp_test.get_async_status_reports_background_work` failed once: after its 60 s `scene_payload_release` had 2 queued, with 90
  shader variants queued. It failed so before with a cold SPIR-V cache (`doc/plans/detail_blend_weight_implementation.md`).
  Supposed: the compiles hold the release back; not traced.

## Needs another platform or hardware

- MSVC, seen twice on one machine: `erhe_geometry.lib : fatal error LNK1235: corrupt or invalid COFF symbol table` in a Debug
  build of the kit test programs (Visual Studio generator, 10 jobs); the same build passed when started again. The second time
  the library was 1.5 hours old and another program had linked with it seconds before. The programs link incrementally, the code
  has `/Zi`, and Windows Defender was on; not known: whether two links read the library at once. To work on when it comes in CI.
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
- `geometry_nodes_smoke_test.py` on Windows: 8 of 2518 checks fail, a PermissionError (file in use) at the end of a section. The first
  are `bake_transform_inputs`, `bake_producer_inputs`, `shape_group` and `link_types`; the others are of `group_*` and `bake_*`.
  Supposed: the script removes its temporary directory while the editor still holds the store of a closed scene.
- `kit_shape_graph_verify.py` on Windows: 4 checks fail, two in `--only-edit` (a directory that is not writable), two in
  `--only-home` (a user directory that cannot be made). Supposed: `os.chmod` does not make a directory read-only there, so the
  write succeeds and the next check meets its result. The script has to refuse the write in another way.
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
