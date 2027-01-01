# Testing

Stability: stable

Unit tests, the editor MCP test suite, the test build trees, and how CI runs
them. Editor-level behavior is verified live through the in-editor MCP server
instead (`doc/agents/editor_runs.md`).

## Suites

Most `erhe::*` libraries have a gtest suite under `src/erhe/<name>/test/`
(asset_store, bfxr, circular_ring_buffer, codegen, commands, dataformat, file,
frame_pacing, geometry, gltf, graph, graphics, hash, imgui, item, math, net, physics,
primitive, property, raytrace, renderer, rendergraph, scene, scene_renderer, sdf,
task, terrain, texgen, usd, utility, voxel, window). Those of gltf, graphics,
scene_renderer and voxel have a second suite, `erhe_<name>_gpu_tests`, that needs a
graphics device; renderer and rendergraph have only that one. The editor has one
under `src/editor/<directory>/test/` for assets, brushes, game, geometry_graph,
level, navigation, renderers, rig, texture_graph and transform, and
`mcp_server_tests` (`src/editor/mcp/test/`) for its MCP server. The programs have
`bfxr_model_tests` (`src/bfxr/test/`), `power_deluxe_core_tests` (`src/power_deluxe/core/test/`), `power_deluxe_net_tests`
(`src/power_deluxe/net/test/`, network games over loopback), `power_deluxe_play_tests` (`src/power_deluxe/play/test/`) and `power_deluxe_agent_tests` (`src/power_deluxe/agent/test/`). `erhe_usd_tests` additionally needs `-DERHE_USD_LIBRARY=lightusd`,
and `erhe_physics_tests` needs a backend that simulates
(`-DERHE_PHYSICS_LIBRARY=jolt`, the default, or `box3d`); a `box3d` tree adds
that backend's own tests to the suite. Each builds an `erhe_<name>_tests`
executable (an `editor_*_tests` one for the editor's), gated behind `-DERHE_BUILD_TESTS=ON` (default OFF). The root
`CMakeLists.txt` fetches googletest once for all of them; a new test directory
links `GTest::gtest`, calls `erhe_add_test(<target>)` (`cmake/functions.cmake`)
and `add_dependencies(erhe_tests <target>)`. `erhe_smoke` (`doc/erhe/smoke.md`)
runs under ctest as a short randomized hierarchy stress run.

- A test `main()` that exercises code which logs must bootstrap logging the way
  `src/erhe/graph/test/main.cpp` does: `erhe::log::initialize_log_sinks()`, then
  `erhe::file::log_file` by hand, then the library's `initialize_logging()`. The
  `log_*` globals are null `shared_ptr`s until then, so the first log call from
  a library under test is an access violation, not a silent no-op.
- The deviceless suites register through `erhe_add_test()`: one ctest test per
  binary, so all its cases run in one process. A process of a Debug binary
  costs up to 0.3 s before its first case, which with one process per case is
  most of a run. `erhe_add_test(<target> SHARDS <count>)` registers a suite of
  more than about 10 s as `<count>` tests `<target>.shard_<index>` (gtest
  sharding), so `ctest -j` runs it on several cores; more shards do not help
  once the longest single case decides the time.
- ctest raises the stack limit of what it starts, so on Unix a test program is
  started through `sh` with the 8 MiB of a program started from a shell (not in
  a sanitizer tree). A case about the depth of a recursion that also runs on
  worker threads calls it on a `std::thread`, whose stack is 512 KiB on macOS.
- `-DERHE_TESTS_PER_CASE=ON` registers every deviceless case as its own ctest
  test instead, for a run whose results must survive a crash in one case.
- The cases of a binary share its process and shards run side by side, so a
  case leaves no global state behind that a later one sees, and writes files
  only under a path no other process uses: `erhe_usd_tests` writes under
  `erhe_usd_test::process_temporary_directory()`
  (`src/erhe/usd/test/test_temporary_directory.hpp`), a directory each process
  claims for itself and removes at exit. `GTEST_SHUFFLE=1 ctest ...` runs the
  cases in random order, which shows a dependency between them
  (`GTEST_RANDOM_SEED=<N>` repeats one); fix it in the test.
- Every registration writes its cases to
  `<build>/test_case_results/<ctest test>.xml` (gtest XML);
  `scripts/ci_run_tests.py` puts them into ctest's JUnit file ("CI" below).
- The `gpu`-labelled binaries register through `erhe_add_gpu_test()`
  (`cmake/functions.cmake`) as one ctest test each, so all cases of a binary
  run in one process against one `Device`: every process pays the window and
  `Device` bring-up (about 1 s on Metal, 2.5 s on MoltenVK), which per case
  made `erhe_graphics_gpu_tests` take about 200 s under ctest instead of 7 s.
  `-DERHE_GPU_TESTS_PER_PROCESS=ON` registers every case of them as its own
  ctest test instead (one process per case), for a run whose results must
  survive a crash or an abort in one case. The fixture keeps the cases of one
  process apart ("GPU test isolation").
- When adding pure-logic code to an `erhe::*` library that already has a
  `test/` directory (geometry operations, math, item/graph logic, dataformat),
  add or extend a test for it. Editor-level behavior is instead verified live
  through the in-editor MCP server.

### What a test costs

A test runs as little as proves its claim; variants that differ in a value
another case already covers are left out:

- A sweep over the range ends of N parameters visits both full corners and
  each parameter alone at its other end from each (2N + 2 value sets, every
  pair of ends of every two parameters), not all 2^N combinations:
  `for_each_corner()` of `src/editor/level/test/kit_shape_test_support.hpp`.
- A value set is generated once per check: a check that also reads the mesh
  takes it from `check_kit_shape(values, mesh)`.
- A fixture builds an object that its cases or loop iterations share once
  (`Shadow_gpu_test::add_sphere()` keeps the last sphere).
- A measurement (timed repeats, a table for a document) is a `DISABLED_`
  case, run with `--gtest_also_run_disabled_tests` when the numbers are
  wanted; the case that asserts stays enabled.
- The `main()` of a binary with death tests calls
  `erhe_disable_core_dumps()` (`doc/erhe/verify.md`): a crash reporter
  otherwise collects a core dump for every expected death.
- A case of more than a few seconds is looked at with a debugger sample
  (`gdb -batch`, interrupt, `bt`) before it is accepted: the time is often
  one avoidable step (a bounding sphere of 33 000 points on a sphere, a
  lattice of 4 million samples), not the thing under test.

## No timing in tests

No test result depends on how fast the machine is:

- A test waits for a condition that is reported: an MCP reply, a condition
  variable, a future. It never sleeps for a time, and never takes "nothing
  happened within 100 ms" as proof.
- To check a state before another thread moves on, the test holds that thread
  with a gate (a `std::promise`) and lets it go after the check.
- A timeout is a guard that only a hang reaches: minutes. The editor's limit of
  an MCP request is 10 minutes on the deterministic clock, 5 s without it.
- A class whose subject is a time limit takes its clock as a parameter, and
  the test moves the time.
- UI, drag, animation and physics run on the deterministic clock ("Verify
  scripts"). Only benchmarks and tests of the wall clock itself run without.
- A test that fails under load and passes alone is a bug of the test or of the
  program. Keep its log until the cause is found.

## `mcp_server_tests`

`mcp_server_tests` is a pure HTTP client of the editor's MCP server, so under
`ctest` editors are CTest fixtures: `mcp_editor` (MCP port 3773) is one editor
shared by every `Mcp_test.*` case, and `mcp_editor_auth` (port 3774) is a
dedicated editor started with a configure-time test token
(`ERHE_MCP_TOKEN_FILE`) for `Mcp_auth_test.*`. The `Mcp_request_test*` cases
test the HTTP side and the token file of the server without an editor.

- Run one `ctest` at a time in a build tree. Two write the generated test list
  at once, which can list cases twice without their fixture, each waiting about
  30 s. Delete the generated `mcp_server_tests[*]_tests.cmake` to repair it.
- Run one `ctest` with `editor` tests at a time on a machine, also in other
  clones and worktrees: the fixture ports are fixed, so the end of one run
  shuts down the editor of the other ("the editor is closing"), and each later
  case of that run then starts an editor of its own, about 40 s each.
- Each fixture's start test runs `mcp_server_tests --start-editor`, which
  spawns `editor` detached from the repo root with its output in
  `logs/mcp_editor_<port>_output.txt` (without the log lines on Windows; a fixture
  setup test must exit before its dependents run, CMake itself cannot start a
  process without waiting for it, and a child that inherits ctest's output pipe
  makes ctest wait for it; the next launch keeps the log and the output of an
  editor that did not shut down as `logs/mcp_editor_<port>_ended.txt` and
  `..._ended_output.txt`, and prints the end of the output), refuses when something already
  answers on the port, and exits once `GET /health` answers 200 (it answers 503
  until the main loop serves requests); the cases wait for that 200 too and run
  one at a time.
- The stop test runs `mcp_server_tests --request-editor-exit`, which waits for
  a still-starting editor, calls that editor's `request_exit` MCP tool and
  waits for it to go away.
- Every case begins with the `reset_editor_state` MCP tool (selection, mesh
  component selection, clipboard, undo/redo stacks, queued operations,
  shader-debug stack and thumbnail slots cleared, window visibility back to the
  startup state, every scene closed - the call returns once the scene list is
  empty) and then prepares its own scene over MCP (create_scene + textured glTF
  import + a material); the last case's scene is reset away at exit.
- Run `ctest -C Debug -R "Mcp_"` from the build directory; the fixture editors
  run with `--headless` (`doc/agents/editor_runs.md` "Headless runs"), so no display is needed.
- Visual Studio's Test Explorer runs the gtest binary directly (no ctest, no
  fixtures): there the binary launches the editors from their compiled-in path
  when nothing answers on the port and stops them at exit
  (`src/editor/mcp/test/editor_launcher.hpp`).
- `Mcp_test.help_manual_counts_the_request_of_an_unattended_run` also launches an editor of its own, on the
  test port + 2, in a scratch working directory under the temporary directory that holds a copy of `config/editor/`,
  a `doc/manual.html` and a link to `res/` (on Windows a junction, which needs no privilege).
- Running the binary by hand against an editor you started yourself: point it
  at that editor with `ERHE_MCP_TEST_PORT` (default 3743); each case waits
  `ERHE_MCP_TEST_TIMEOUT_S` seconds (default 30) before launching one.
- The editors run on the deterministic clock (`ERHE_DETERMINISTIC_CLOCK=1`),
  with the default window layout (`ERHE_DEFAULT_LAYOUT=1`), in automated test
  mode (`ERHE_AUTOMATED_TEST=1`) and at the full
  frame rate (`ERHE_DISABLE_POWER_SAVE=1`, `ERHE_FRAME_PACING_ENFORCE=0`), all
  set by the launcher ("Verify scripts" below, `doc/agents/editor_runs.md`), and no case waits with a
  time-based sleep: `wait_until_idle()` reads `get_async_status` after two
  `advance_time` frames until two consecutive reads are idle, a save is read
  with `get_save_status` between `wait_frames` calls, and the double-click
  case follows one click with the next at once (the gesture tools hold a new
  click's press until ImGui's double-click window has passed). Only the
  startup waits for `/health` with a sleep between attempts, before an MCP
  server answers anything.

## Verify scripts

`scripts/package_verify.py` tests release packages ([building.md](building.md) "Testing a package"). It runs
`scripts/bfxr_verify.py` and `scripts/power_deluxe_verify.py` with `--packaged`, which leaves their working directories
without `config/` and `res/`, so the program reads those of its package; `bfxr_verify.py --without-synth <name>` names a
synth that the program was built without.

`find_free_port()` of `scripts/power_deluxe_verify.py` gives a port to one caller only, of all scripts that run at the time: it holds the
UDP port of the same number until the process ends. A script that needs a port takes it from there.

`Player` of `scripts/power_deluxe_verify.py`, which starts every `power_deluxe` of the verify scripts, of `scripts/power_deluxe_manual.py` and of
`scripts/package_verify.py`, sets `ERHE_POWER_DELUXE_LISTEN_ADDRESS=127.0.0.1` ([power_deluxe.md](power_deluxe.md) "Open to the Internet"): the lobbies of the
tests are reached from this computer alone, and the firewall of Windows does not ask about them. `environment={"ERHE_POWER_DELUXE_LISTEN_ADDRESS": None}`
takes the variable away; one check of `--only-game` does so and reads from the system that the lobby listens at `0.0.0.0`, on Linux and Windows and
not with `--packaged`. `find_free_port()` probes the port at `127.0.0.1`, and at all interfaces with `find_free_port("")`. `scripts/power_deluxe_host.py`
keeps the value of its caller, so its host listens on all interfaces unless the variable is set.

### The Vulkan floor

With a Vulkan build, `scripts/power_deluxe_verify.py` runs any group on less than the driver has (`doc/plans/power_deluxe_android.md`
"Floor"):

| Option | What every program of the run sees |
|---|---|
| `--vulkan-floor` | `ERHE_VULKAN_MAX_API_VERSION=1.1` and `ERHE_VULKAN_DISABLE=floor`: Vulkan 1.1 without any optional feature ([erhe/vulkan_backend.md](erhe/vulkan_backend.md) "Version and requirements") |
| `--tablet-profile` | the device of the profile of the tablet ([reference/tb328xu_vulkan.md](reference/tb328xu_vulkan.md)), through `VK_LAYER_KHRONOS_profiles` of the Vulkan SDK; the script makes the copy of the profile with a `minUniformBufferOffsetAlignment` of 64 |

With either, the script turns the validation layer on in the `config/` of the working directories that it makes (a
directory of `--cwd` that already has `config/` keeps it), and at the end it looks at the logs of the programs. The run fails when a
log has a validation error or "A draw or dispatch is skipped", or does not show the validation layer and the requested
version and features, and when no log of a program with a Vulkan device was found. `--tablet-profile` ends at its start with a
message when the profiles layer is not found. Neither goes with `--packaged`.

A script that launches an editor takes its environment from
`scripts/editor_build.py`: `check_environment()` for a check (the variables
above), `measurement_environment()` for what is timed (the wall clock, the
default window layout). Both start the editor in automated test mode, where
it ignores the user's mouse and keyboard (`doc/agents/editor_runs.md`
"Automated test mode"). A variable the caller has set stays.
`launch_editor()` there launches one and returns its process and port once
its log says it serves calls; the editor writes below the working directory it
is given (it sets `ERHE_USER_DIRECTORY`), never into another clone.
`stop_editor()` there ends it with SIGTERM, on Windows with the MCP tool
`request_exit`, and raises when the exit code is not 0 or when the editor had to
be killed after the timeout; neither way asks about unsaved changes.
`Editor.stop()` of `prepared_asset_verify.py` turns that into a failed check of its `RESULTS`;
a script that counts its checks itself calls `Editor.stop_or_raise()`. A script that ends an editor
hard on purpose calls `Editor.kill()`.
What the editor prints on its standard streams goes to a file beside its log
(`verify_log_output.txt`). When it ends with an error, copies of its log and its
output stay in `logs/failed/` under the time and the pid of the run, the last
20 runs of them, and the end of the output is printed (`Logged_process`). A
script starts no program with its output thrown away. A script takes
`--editor` and `--port` from `prepared_asset_verify.add_editor_arguments()`
and its client from `editor_client()`, which launches a headless editor for
the run, or attaches to the one `--port` names.

Measurement scripts wait for the state they measure through the editor log
or MCP. The scene load profiler waits for the `scene_payload_release`
background work to drain before reopening a scene. The Tracy scripts read
`tracy_connected` from `get_server_info` before opening the measured scene or
ending a startup capture. Quiet warm-up and sampling intervals run against
the wall clock without MCP traffic, and a process exit ends them early.

The MCP-driven verify scripts (`scripts/level_tools_verify.py`,
`scripts/curve_verify.py`, `scripts/navigation_verify.py`,
`scripts/prepared_asset_verify.py`, `scripts/prepared_asset_bistro_verify.py`,
`scripts/level_shape_render.py`, `scripts/foliage_wind_verify.py`, `scripts/terrain_verify.py`,
`scripts/character_verify.py`, `scripts/physics_play_verify.py`, `scripts/animation_verify.py`, `scripts/sdf_function_verify.py`,
`scripts/texture_graph_node_verify.py`, `scripts/texture_graph_smoke_test.py`, `scripts/graph_demos_verify.py`) launch their headless editor through
`prepared_asset_verify.Editor`.

`scripts/save_overlap_verify.py` checks that a scene save holds every node
while the hotbar quad and the Brush tool preview leave and enter the scene, that
a Paint tool drag during a save paints nothing, for
glTF and USD (`--only-gltf`, `--only-usd`), and that a save fails and keeps the
old file when released triangle data cannot be read back
(`doc/editor/scene_serialization.md` "Saving in the background"). A round in
which the pointer did not move while the save ran fails; `--nodes` makes the
saves longer, `--rounds` repeats them.

`scripts/save_close_verify.py` checks that Close and Exit with Save hold while
the save leaves edits of a terrain or of a kit shape's graph out, and go on once it does not,
and that they ask when a USD file cannot hold content of the scene
(`doc/editor/operations.md` "Unsaved changes").

`scripts/skinned_mesh_gltf_verify.py` checks that skinned USD meshes in a glTF
scene survive save, close and reopen (`doc/erhe/gltf.md` "Skins on export"):
joints, weights, posed vertices computed from the file, and the picture; the
export of a USD scene, a skin with a deleted joint, and a save that fails, after
which the files on disk, the edit and the unsaved mark are as before.

`scripts/lock_edit_verify.py` locks every item of scenes with each kind of item,
saves them as glTF and as USD, opens and imports the files, and checks that each
item with the lock is sealed and refuses an edit, also after undo and redo of
the import, and that a save names each item whose lock the file does not hold
(`doc/erhe/item.md` "Locks of a loaded tree").

`scripts/normal_edit_verify.py` checks normal and tangent frame editing
(`doc/editor/operations.md` "Corner frame edits"); `--only numeric` covers the
MCP tools: Geometry values, GPU vertex bytes, undo and redo, addressing, the
normal style change on a shared Geometry, refused input, pastes and new brush
instances at two scales with their body mass after an edit, and a glTF scene save
and open. `--only move` covers vertex moves (`doc/editor/transform.md` "Live
vertex writes"): the bytes of every GPU vertex copy held in a drag against the
committed ones, undo, redo, cancel, hard edges, a tilted normal, smooth, flat
and corner normal primitives, extrude, slide, and edits queued in one frame.
`--only curvature` reads the Normal Curvature debug mode
(`doc/erhe/shader_variants.md` "Normal curvature") back from linear images:
spheres at two scales and distances and with inward faces, a plane, a box, the
range argument, and a normal edit with its undo. A sphere's value is the median
over the inner 90 % of its disc's radius, which leaves out the silhouette. `--only corner` checks the mode buttons and corner selection
(`doc/editor/mesh_component_selection.md`): the highlighted button, clicks
beside one point on two faces, every flush and expand between corners and the
other kinds on a box and on a box with a face missing against sets computed
from the topology, invert, grow, linked, ring and box select, the spreadsheet's
Corner tab, topology tools, keys and transforms that change nothing, and the
selection across a frame edit, a vertex move and a Catmull-Clark; it writes
`corner_mode.png` and `point_mode.png` into `logs/normal_edit_verify/`.
`--only weld` checks Weld and Unweld (`doc/editor/operations.md` "Weld and
unweld") in every mode on a box and a smooth sphere: the GPU normals against
ones computed from the positions, one undo entry, exact undo and redo, the
welded corners and hard edges read over MCP, instances of a brush in Shared and
Fork mode, vertex moves afterwards, the toolbar and Operations buttons and a
command, the toolbar's width in every mode, the marks in `weld_*.png`, and the
error reply of geometry operations that corner mode refuses.
`--only display` checks the frame vectors (`doc/editor/mesh_component_selection.md`
"Frame vectors"): which are drawn in every mode on a box, a half-welded point and a
sphere, their directions, lengths and starts against the corner frames and the
node's transform (turned, scaled, mirrored), the settings and the toolbar menu, what
makes the lists again and that an idle frame, a node move and a camera move do not, a
held vertex drag against the committed one, hover, the limit, and the hard edges of a
mesh with more than fit.
`--only gizmo` checks Rotate Normals and Rotate Frames (`doc/editor/transform.md` "Frame
rotation"): the held bytes of every GPU copy against the committed ones, the vectors on
the screen on stretched and mirrored nodes, undo, redo and cancel in every component mode,
a `point_normals` primitive, several meshes, brush instances in Shared and Fork mode, a
second instance placed after each kind of edit of the first, what ends a held rotation, a
pointer drag on a ring with snapping and Escape, and the Normal Curvature image while held;
it writes `gizmo_*.png`.
`--only tip` checks the drag of a vector's tip (`doc/editor/transform.md` "Tip drag") with
scripted pointer input: the hovered tip, the tip under the pointer and the turned corners in
every mode, on welded points, on stretched and mirrored nodes, held against committed, one
undo entry, undo and Escape, what turns with a selected and an unselected vector and with
Shift, twists that keep the normals, also seen along their plane, snapping, the pointer over
the silhouette and back, clicks, the Box gesture, the gizmo's rings, a resting pointer, vectors
off, and an instance in Fork mode; it writes `tip_*.png`.
`--only frame_gizmo` and `--only frame_sphere` check the gizmos on the selected normals
(`doc/editor/transform.md` "Frame gizmos"), the first the rings, the second the size under the
pointer against the length of the line, a sphere larger than the view, the drags of the sphere, what each transform mode shows and the round ends of the tapered lines; they
write `frame_gizmo_*.png`, `frame_sphere_*.png`, `frame_length_*.png`, `frame_fill_*.png` and
`frame_corner_marks.png`. `--only held` checks other edits of a mesh while an edit of it is held
(`doc/editor/transform.md` "Other edits of the mesh meanwhile").
`--only properties` checks the Properties window's selected element rows
(`doc/editor/properties_window.md` "Selected elements") with scripted pointer and keyboard
input: the rows with the selection, equal and mixed values, typed and dragged values against
the Geometry and the GPU vertices, one undo entry, Escape, refused input, two meshes and a
brush instance in Fork mode; it writes `selected_elements.png`.
`--only hotbar` checks that the Hotbar covers the gizmos and mesh components behind it
(`doc/editor/tools.md` "Hotbar"); it writes `hotbar_*.png`.
`--only commands` checks the normal commands (`doc/editor/operations.md` "Normal commands").
The script launches through `prepared_asset_verify.editor_client()`.

`scripts/shader_start_bench.py --editor <editor>` measures, on the wall clock,
a headless editor's start time (frame 12), the time until it is idle with no
background work, its `Startup builds:` counts (with `--scene`, the
`Session builds:` counts, which hold the scene's builds), `main_ms` / `render_ms` and GPU
timers, in `cold` cases (no `spirv_cache/` or `pipeline_cache/`, driver disk
cache off) and `warm` cases (the caches a drained run left), `--rounds` times each
(5 by default), and prints one table line per case; `--scene <file>` opens that
scene from a startup script, `--edit` adds the frames after the edits
`--edits` names (default a material edit, a graphics preset change and a shader
file edit; also a texture assignment, a light added and removed, and the
automatic clustered light shading threshold crossed and back), one table line
per edit with its builds and its longest tick against the R18 budget, and `--key-census` prints how
many distinct shader keys remain with each candidate run-time axis and each
conversion group removed
(`doc/plans/shader_variant_fast_start_design.md` D21). `--until start|drain|rest`
says what a run waits for before the editor exits (default `rest`, the whole
list above; `start` ends a run at the start time, a few seconds instead of up
to 17). Two editors (`--editor` twice), or one editor with `--b-set
[file:]key=value` settings or `--env-b NAME=VALUE` for its second side, run
alternately, A first in even rounds and B first in odd ones, and a comparison
table prints both medians and B - A; `--until-separated` stops after 3 rounds
once the two are decided and runs up to `--max-rounds` otherwise. `--phases`
prints the startup phase lines of a run's log with their times, and `--quick`
is `--until start`, cold only, 3 rounds, `--until-separated` and `--phases`:
a two-editor comparison of the default scene and Bistro (`--scene` given
twice, `default` naming the default scene) takes about 40 s. Warm runs start
from the caches of one priming run per editor that waited for all background
work. The editor runs from a scratch directory under `logs/shader_start_bench/`
(`work/`, or `work_a/` and `work_b/`), which also receives one JSON and one
editor log per run. A timing run is made with a Release editor and nothing else
running on the machine.

`scripts/shader_variant_verify.py` checks the shader variant paths
(`doc/plans/shader_variant_fast_start_design.md` D22.2), one headless editor per
group (the failure group: one per half), each in its own scratch directory
`logs/shader_variant_verify/<name>/` with `config/` from HEAD, no caches and, but
for `--no-validation`, the Vulkan validation layer (a message fails the group):
`--only-images` renders the default scene and test scenes (material axes, graphics
preset values, light limits, every brushed metal texgen mode, every
`Shader_debug` mode, the solid wireframe style, World-space meshes, terrain,
wind, DDGI, lightmap) with `generic_only` and with `specialized_only` through
`render_scene_image`, compares them within 4/256 per channel, compares the id
pass of the materials scene (`get_visible_entries`: every primitive's pixel
count, the alpha-test and screen-door discards included) on both paths, and
fails for a value of a run-time axis of `get_shader_variants` that no generic
shader drew (an entry counts when its `used_frame` moved during the
`generic_only` render and it drew through its generic shader; the viewport
windows are hidden so they stamp nothing; it also lists the candidate axes
drawn with fewer than two values; a shadow depth bit count that the device has
no format for is named and not required), for a shadow tint render without generic
tint casters of the blended, screen-door and alpha-test modes, and for a
generic shader that failed to build;
`--only-switch` drains a cold `generic_then_specialized` start and checks the
counts and one image on each path; `--only-edit` checks that a material edit
which changes a key builds nothing synchronously; `--only-reload` edits
`standard.frag` in a scratch copy and checks the reload and the rebuild;
`--only-failure` injects an `#error` under one specialized axis value and under
`ERHE_GENERIC`. It waits for the `shader_variants` owner of `get_async_status`,
not for `background_idle`.

`scripts/physics_play_verify.py` checks stopped scenes, the controls,
body poses and both ways to end a play (`doc/editor/physics.md` "Controls").
Use `--only-gate` for operations and background work held during play,
`--only-affordances` for input through the windows and `--only-exclusivity`
for animated nodes with physics bindings. `--cwd` selects the working
directory and `--screenshot-dir` keeps the controls and conflict images.

`scripts/animation_verify.py` (groups `--only-light-camera`, `--only-material` and `--only-scene`: a glTF with ERHE_animation channels; scene images at two playhead times differ from each other and from the image before the play, and the image after the stop equals it byte for byte; `--only-expression`: a Properties row gives an animated value no expression; `--only-window`: the Animation window's channel labels, component names and interpolation menu of a color, a scalar, a bool and a transform channel, read through `get_scene_animations`, a screenshot of the list, and the key and transport buttons with two scenes; `--only-rows`: keys, autokey and the adoption of a pose through the Properties rows, `--shots` keeps the images; `--only-adoption`: selecting and scrubbing change no authored value, and gizmo, numeric, MCP, row and camera edits at a paused pose, their undo, redo, cancel and refusal; `--only-sequence`: the rows of a sequence and its clips, + Key with the sequence as source, the key marks in the time of the clip and the close of the scene; `--only-timeline`: the Timeline window through the input tools, its transport, selection, view, track headers, inspector and double-click, with `--shots` images of it wide, narrow, reduced to its ruler, beside the Animation window and for a scene without a sequence; `--only-timeline-edit`: its gestures - a drop, a move, a trim, a retime, a duplicate, the menus and the Delete key, each with its result and its one undo entry, the pose in the middle of a move, a place the sequence refuses, snapping, Escape and the refusals during a drag and a physics play, with `--shots` images of the previews, the menus and a drag; `--only-timeline-frames`: the frame fields, the frame rate field with one undo entry and 23.976 fps, the scrub and the key drag that land on frames in both windows with their magnets and Ctrl, the play and target refusals during key and tangent drags, Escape, release and undo, and a screenshot of each toolbar; `--only-physics-gate`: the sequence that plays and seeks while a scene with a dynamic body plays physics and is unchanged by a revert, the key entries of a Properties row and the Animation window's key buttons disabled with the play's text, `sequence_edit` and `animation_create_key` refused, and all of them working after the stop) is one of them. `scripts/material_maker_import_verify.py`
(groups `--only-import`, `--only-undo`, `--only-roundtrip`, `--only-render`,
`--only-inline`, `--only-sdf` with images in `<--out>_sdf`,
`--only-material` (an import with a created Material; undo and redo of
the Graph Texture, the Material and the bakes), `--only-assign` (an import
with `assign_to` onto a cube: primitive 0 and `"all"`, undo and redo in one
entry, the target ignored with material `none`, refusals; the render is
`<--out>_assign/assign.png`),
`--only-browser_row`, `--only-browser_tooltip`, `--only-browser_import`
and `--only-browser_drag` (drags onto a viewport over a mesh, over no mesh
and onto a hierarchy row)
(the row's context menu verbs, one and two scenes, the "Not imported" line
of the Material Maker Import window, a double click importing nothing;
`<--out>_browser_menu.png`), which write their
fixtures and a manifest into `res/editor/assets/material_maker_verify/` and
remove it, the tooltip group writing `<--out>_tooltip_*.png`;
`--material-maker` or `MATERIAL_MAKER_DIR` names the Material Maker
checkout, else the repository fixture is imported) launches through its own
`Editor` in `--cwd`, a working directory where `config/` is the
committed one. `scripts/material_maker_survey.py --dir <graphs>
[--workdir <dir>]` imports every `.ptex` or site-API JSON of a directory
through the same `Editor`, renders each graph and prints whole, partial
and refused imports, the most common left-out types and reasons, the
approximate rows used and failed or crashed renders; it makes no network
access unless `--fetch-sample N --seed S` asks for a sequential download,
cached in `--dir` outside `res/` and never committed. The editor runs on its deterministic clock
and every wait reads the condition it waits for (AGENTS.md "Waiting for the
editor: no time-based sleeps"):

- `Editor` launches the editor with `ERHE_DETERMINISTIC_CLOCK=1`
  (`doc/editor/editor.md` "Clock"): every frame advances the host clock, and
  with it ImGui (double-click window, hover and tooltip delays, key repeat),
  transform animations, animation playback and the simulation, by exactly
  1/60 s. A run times the same on every machine: the ImGui double-click
  window, for one, lasts the same number of frames on every run. A caller
  that measures wall time sets
  `ERHE_DETERMINISTIC_CLOCK=0` in its own environment before it constructs
  `Editor`.
- `Editor` also sets `ERHE_DISABLE_POWER_SAVE=1`: a windowed editor a script
  launches is unfocused, and power save would cap it at `unfocused_fps`
  (`doc/editor/editor.md` "Power save"). Each script that launches an editor
  itself decides the same. It sets `ERHE_FRAME_PACING_ENFORCE=0` too
  (`doc/editor/editor.md` "Power save"): every MCP call waits for a frame,
  about 17 ms under the pacer of a 60 Hz display and 1.6 ms without it.
  The wall-clock benchmarks (`bistro_frame_bench.py`,
  `render_thread_bench.py`) and `frame_pacing_live_gate.py` set it.
- The main loop serves the MCP queue once per frame, so each call of a client
  that waits for its reply lands in a later frame than the one before. A poll
  loop on an MCP query therefore reads once per frame without a sleep.
  `Editor.wait_idle()` returns once `get_async_status` reads settled in three
  consecutive calls, that is three consecutive frames.
- A check that compares two images of one state waits until the
  `shader_variants` owner of `get_async_status` `background` reads 0 queued,
  running and ready: a generic shader and its specialized variant agree only
  within a tolerance (`doc/erhe/shader_variants.md`), so an image drawn before
  the variant is published can differ from one drawn after it.
- What no MCP query serves frame by frame - a line in `logs/log.txt`, or
  `get_save_status`, which is answered off the main loop - is read again after
  `Editor.wait_frames()` (the `wait_frames` MCP tool, which returns after the
  given number of frames). A check that something does NOT happen watches a
  window of frames (`NEGATIVE_WINDOW_FRAMES`, 30 frames).
- A check that must see every fixed step (`character_verify.py
  --only-stations`) switches the clock to manual mode (`advance_time` `mode`
  `manual`) and queues one fixed step (1/240 s) in each frame's `batch`,
  together with the reads of that frame, so the simulation advances one step
  per frame and no step goes unread; it sets `wall_clock` mode back at the
  end.
- A wait of `level_tools_verify.py` whose condition never holds prints
  `NOTE: ... gave up` with its callers and the last state: it cost its whole
  limit and its condition is wrong or the check after it is too weak.
- A context menu, a window or a row is awaited by reading it
  (`get_imgui_windows`, `get_imgui_items`) until it shows or is gone.
- Separate press calls stay single clicks: the gesture tools hold the first
  press of a click (`mouse_click`, `imgui_click`, `mouse_drag`) for whole
  frames while ImGui would take it as the second click of the previous one
  (`doc/agents/mcp_ui_driving.md` "Standing rules"); the `double` argument makes a
  double-click on purpose.
- Before the MCP server answers, the editor's startup is read from the
  `MCP server: listening` line in the log; between readings the script waits
  on the editor process itself (`Popen.wait` with a 0.1 s timeout), which
  returns at once when the editor exits during startup.
- `get_transform_handles` finds a grab point per handle from the handle's
  geometry, confirmed by the editor's own pick, and searches the 81 x 81 grid
  of picks (about 0.25 - 0.8 s in a Debug editor) only for an expected handle
  it could not confirm (5 of 241 calls of a full level_tools_verify run, 12
  of 55 in curve_verify, whose gizmo shows its XZ plane small); `handles:
  false` answers `probe_points` alone, which the gizmo grab helper uses for
  its probe call.
- `erhe_mcp.skip(label, reason)` reports checks that cannot run here (a
  library not built, a download not there): they count neither as passed nor as
  failed, and the last line of the run names them. A refusal is checked with
  `erhe_mcp.check_refused()`, which looks for the reason in the error; a closed
  scene with `erhe_mcp.wait_for_scene_release()`, which waits for the line of the
  leak watchdog. `erhe_mcp.report()` fails a run without a check.
- `Editor.call()` takes `timeout_s` (default `erhe_mcp.DEFAULT_TIMEOUT_S`,
  60 s, the `McpClient` socket timeout: a large mesh or terrain takes over
  10 s to make in a Debug build); a tool that defers until editor work ends - `get_geometry_graph`
  while a graph run builds raymarch programs, `render_scene_image` while a
  raymarch pipeline variant builds - is called with a longer one
  (`sdf_function_verify.py` uses 120 s).
- `sdf_function_verify.py --only-responsive` (run first in a full run)
  needs a cold start and checks it before the launch: no `spirv_cache/` or
  `pipeline_cache/` in the repository root and
  `MESA_SHADER_CACHE_DISABLE=true`.

The rigging scripts (`scripts/ik_interactive_pass_verify.py`,
`scripts/skeleton_editing_verify.py`, `scripts/viewport_input_focus_verify.py`)
launch headless with the same two environment variables, and their
`Editor.create_scene()` isolates the
new scene's viewport (`scripts/mcp_viewport_isolation.py`): a new scene's
viewport opens as a hidden dock tab behind the Default Scene's.

`--jobs <n>` of `level_tools_verify.py`, `terrain_verify.py`,
`material_maker_import_verify.py`, `prepared_asset_verify.py`,
`rc_texel_verify.py`, `texture_graph_smoke_test.py`,
`geometry_nodes_smoke_test.py` (its files live in `logs/geometry_smoke/`) and
`skeleton_editing_verify.py --launch` runs groups in editors side by side
(`scripts/verify_jobs.py`, whose docstring shows how a script takes part;
three on a 12 GB GPU, two for the Material Maker graphs; `doc/plans/test_process_launches.md` "Editors
side by side" has the measurements):

- Each job is a run of the script with an editor and a working directory of
  its own: `config/` copied, `res/`, `spirv_cache/` and `pipeline_cache/`
  linked (both caches are written through a temporary file and a rename),
  its own `logs/verify_log.txt`, and the MCP port its editor finds free. The
  images the groups write under `logs/` are copied to the main `logs/` at
  the end.
- The jobs' graphics presets hold one shadow mapped light per light type
  and no MSAA (`lighten_graphics_presets()`; `ERHE_VERIFY_JOB_MSAA=4` keeps
  MSAA) and their editor window is 1536 x 960: the editors share one GPU,
  which serves their frames in turn.
- A job runs one consecutive range of groups in their full-run order. Each
  job starts with its own editor state. The runner divides the ranges by
  about equal time using a snapshot of `logs/<script>_group_seconds.json`.
  Without measurements it divides them by count. Finished jobs contribute
  their measurements to the next run.
- `ERHE_VERIFY_KEEP_JOBS=1` keeps the jobs' directories for their logs.
- `prepared_asset_verify.py --cwd <dir>` uses that directory's config,
  resources, logs and cache. Export, re-export, Quest target and export
  settings share one group because they use the same source and prepared
  files. A job launches the editors its groups need in sequence. `--keep`
  preserves the generated fixtures and the job directories.
- `res/` is one directory for all jobs: checks that write under it are one
  group (the Asset Browser checks of `material_maker_import_verify.py`).
- When a failed GPU allocation ends the editor of `level_tools_verify.py`
  (the process is gone and its log names `VK_ERROR_OUT_OF_DEVICE_MEMORY`),
  the group that ran is no failed check: the script prints `RERUN:`, starts a
  new editor from the configuration the run began with, runs that group again
  alone and then the groups not run yet. The checks the group made before
  the editor ended stay counted, failed ones too. A group that runs out of
  memory alone as well fails the run, which names the groups not run. The end
  of the output lists the groups that ran again, and
  `logs/verify_log_out_of_gpu_memory_<n>.txt` keeps the ended editor's log
  with its memory state: a group that turns up there again and again points at
  memory the editor does not give back.
- `editor_level_tests` loads the shipped kit shape files, so its cases check the
  file of a converted shape; `kit_shape_files_verify.py --compare-editor <editor of an older build>` proves that
  a change of the kit keeps every byte of the shapes' meshes, and `--only-switch` compares
  a file with the C++ shape in the editor, `--shapes <id> ...` the named shapes
  alone. It runs two editors side by side; `--measure` also prints the times of
  handle drag steps and of placing 500 pieces, one editor at a time.
- `level_tools_verify.py --groups "<name>,<name>"` runs the named groups of the full run alone in
  the given order, in one editor: the way to find a group that fails only
  after another.

`level_tools_verify.py` and `terrain_verify.py` lay out the editor window
themselves (`Window_layout` in `scripts/verify_window_layout.py`, MCP
`set_window_layout`): the group's viewport and, docked in at most two
columns at its left, the windows the group lists in `GROUP_WINDOWS`; every
other window is closed and none floats, so the viewport keeps at least 60 %
of the width at any editor window size. A window a check shows or addresses
by name is docked on the spot, which moves the viewport: a check that measured
it before aims at the wrong place. The group of `level_tools_verify.py` then
fails its "shows only the windows it lists" check, that of `terrain_verify.py`
prints a `NOTE:`; both name the window to add to the list. Checks
of cases a user is unlikely to meet (closing a scene mid-stroke) are
mothballed: they run with `--mothballed` only.

`prepared_asset_verify.py` starts with a viewport-only layout. The cache
checks dock the Texture Graph window when they show it to check how
visibility affects baking.

`rc_texel_verify.py` docks each station in a viewport-only layout when
it launches the editor. Each station and each mask decomposition can run
in its own job.

`texture_graph_smoke_test.py` docks the Texture Graph window beside the
viewport in its own editors. Sections control its visibility when they
check which bakes the editor keeps in memory. The last job provides the
final screenshot.

`skeleton_editing_verify.py --launch` docks the active scene viewport and
the Hierarchy and Properties windows each group uses. `--only` selects
groups for a focused run.

`scripts/verify_timings.py <script> <its arguments>` runs a script that
launches through `prepared_asset_verify.Editor` (level_tools_verify and
curve_verify take `--timings` instead) and prints where its time went: wall time per top-level check group, the time
in each `Editor` wait (startup, wait_idle, save, close, ...), the sleeps by
the wait or function that slept, and count and time per MCP tool.

On an M4 Pro with a headless Metal Debug editor, the full
`level_tools_verify.py` run takes about 5 minutes and `curve_verify.py`
about 1 minute (a RelWithDebInfo editor of the same tree, whose `ERHE_VERIFY`
checks stay on: about 3.7 minutes and 30 s). Most of what remains is the
editor's own work in a Debug build: piece generation (`level_place_pieces`),
drags, renders and the editor startups (about 9 s each).
`editor_level_tests` takes about 67 s serially; its cases are independent,
so gtest sharding runs every case in parallel processes
(`seq 0 9 | xargs -P 10 -I{} env GTEST_TOTAL_SHARDS=10 GTEST_SHARD_INDEX={}
bin/Debug/editor_level_tests --gtest_brief=1`; the slowest cases, the three
`Kit_dune_widths` sweeps, take about 5 - 7 s each), as does
`ctest -R editor_level_tests -j <N>` with its registered shards.
`ctest -C Debug -L editor -j1` takes about 43 s, of which the two fixture
editors' startups are about 18 s.

## Build trees with tests

- The macOS `configure_xcode_*.sh` scripts and `configure_vs2026_vulkan.bat`
  enable tests by default. On Windows, `scripts\configure_tests_asan.bat`
  produces a dedicated test configuration (`build_tests_asan/`, OpenGL + ASAN
  + tests ON); the other configure wrappers leave tests off -- every wrapper
  passes extra arguments through to cmake (`%*` / `"$@"`), so pass
  `-DERHE_BUILD_TESTS=ON` to get tests in a regular build tree.
- For performance measurement, `scripts\configure_tests.bat` produces
  `build_tests/` (no ASAN, profiler none; VS generator, so `--config Release`
  and `--config Debug` build from the same tree) -- used by the geometry
  timing harness, see `doc/erhe/catmull_clark.md`.
- With tests enabled, the `erhe_tests` target builds every test executable
  the configuration defines (each test `CMakeLists.txt` registers its target
  with `add_dependencies(erhe_tests ...)`; a new test target must do the
  same).

## Labels

Two ctest labels partition the tests by what they need: `gpu` (they bring up a
graphics `Device`: `erhe_graphics_gpu_tests`, `erhe_gltf_gpu_tests`, `erhe_renderer_gpu_tests`,
`erhe_rendergraph_gpu_tests`, `erhe_scene_renderer_gpu_tests`, `erhe_voxel_gpu_tests`)
and `editor` (they drive a running editor: `mcp_server_tests` and its
fixtures). A machine without a GPU runs `ctest --label-exclude "gpu|editor"`;
a new test that needs either must carry the label. A new binary that
brings up a `Device` registers with `erhe_add_gpu_test(<target>)`, which
applies the `gpu` label in both registration modes; `ctest -L gpu` then runs
one process per binary, or one per case in a `-DERHE_GPU_TESTS_PER_PROCESS=ON`
tree. Both labels hold the ctest lock `gpu_device`: whatever `-j` says, such
tests run one at a time, beside the deviceless ones. The GPU tests start after
both test editors have exited (`DEPENDS`), since an idle editor renders frames
and slows them down.

A Vulkan tree has `erhe_graphics_gpu_tests` twice. The second entry,
`erhe_graphics_gpu_tests.fallbacks`, runs the same binary with
`ERHE_VULKAN_DISABLE=descriptorIndexing,synchronization2,pushDescriptor,vertexPipelineStoresAndAtomics`, so a
regression of what the backend does without these features fails a test on a
driver that has them ([erhe/vulkan_backend.md](erhe/vulkan_backend.md) "Version and
requirements"). It writes its artifacts to `gpu_test_results_fallbacks/`.

## Discovery

The trees and suites with one ctest test per case (`ERHE_TESTS_PER_CASE`,
`ERHE_GPU_TESTS_PER_PROCESS`, `mcp_server_tests`) discover their cases when
`ctest` runs, not as a post-build step: the top-level `CMakeLists.txt` sets
`CMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE PRE_TEST`. Keep it that way --
MSBuild's `Exec` task turns any stderr output of a post-build discovery run
into a build error even when the run exits 0, so a test binary that prints
anything at startup breaks the Visual Studio build. Precedent: Tracy's
`SymInitialize FAILED with code 0xc0000004` warning failed the Windows CI test
builds while discovery ran post-build.

`erhe_test_discovery_lock(LOCK)` before and `erhe_test_discovery_lock(RELEASE)`
after the `gtest_discover_tests()` calls of a directory let several `ctest`
runs start together: the first one writes the list of cases, and the others
wait for it. Without the lock they write into one file, and cases are in the
list twice, some of them without their fixture and labels.

## GPU test isolation

The GPU tests derive their fixtures from `erhe::graphics::test::Gpu_test`
(`src/erhe/graphics/test/gpu_test_fixture.hpp`; the renderer, scene renderer
and rendergraph fixtures derive from it too). A derived fixture calls
`Gpu_test::SetUp` first; one that holds device objects as members releases
them in its own `TearDown` and then calls `Gpu_test::TearDown`, so their
deferred releases are retired and counted inside the case. Since the cases of
one binary share one `Device`, the fixture makes each case start
from the same device state, whatever ran before it:

- **Settling.** `SetUp` and `TearDown` wait the device idle and then run
  empty frames (`wait_frame()` + `end_frame()` + `wait_idle()`, at most four)
  until no deferred release is left: completion handlers and ring buffer
  ranges queued while no frame is open are keyed to the next frame, which the
  Metal backends retire only once that frame has ended (Vulkan's `wait_idle()`
  drains them itself).
- **Open frames.** `TearDown` ends every frame a failed case left open
  between `wait_frame()` and `end_frame()`, oldest first, and fails the case
  naming the frame ids, so the next case starts with no frame open.
- **Caches.** `TearDown` drops the render pipeline cache
  (`Device::clear_render_pipeline_cache()`; the Vulkan pipeline map is keyed
  on raw handles a driver may recycle) and settles again for the pipelines'
  deferred destruction. No other device-level cache needs a reset: bind state
  lives in the command encoders on Vulkan, Metal and Metal 4 (Metal's
  `reset_shader_stages_state_tracker()` is a no-op), the OpenGL state tracker
  mirrors the context's own state, and the remaining caches (compatible
  render passes, the blit-framebuffer pipelines per format, the SPIR-V and
  shader source caches) are keyed on their full content.
- **Counter check.** `SetUp` fails the case when a frame is open (no case
  left it open, so something outside the cases did), then snapshots
  `Device::get_debug_state()` (open frames, ended frames not yet retired, uncompleted command buffers, queued
  completion handlers, busy ring buffers and their bytes in use) after
  settling; `TearDown` fails the case, with both snapshots in the message,
  when a frame is still open or a counter grew past the snapshot. The ring
  buffer count itself may grow (the pool keeps one warm buffer per usage
  class) and is only reported.
- **Validation.** `SetUp` clears the runtime validation-message list;
  `TearDown` fails the case for every validation error emitted during it and
  prints the warnings.

An order dependency between cases shows up when the cases run in a random
order: `--gtest_shuffle --gtest_random_seed=<N>` on any GPU binary, or
`SHUFFLE=1 scripts/run_graphics_tests_metal.sh` for `erhe_graphics_gpu_tests`
(the seed is printed; `SEED=<N>` repeats one). A failure that appears only in
some order is fixed in the test or in the state it leaves behind, not by
pinning the order.

`gpu_test_sdf.hpp` in `erhe::gpu_test_support` (`Sdf_gpu_test::run_sdf_map`,
`expect_sdf_map_matches`) runs an emitted `sdf_map` on the GPU and compares
it with the CPU `evaluate()`; it is header-only, so the including test target
links `erhe::sdf`. `Sdf_glsl.cross_check` and `Sdf_grid_glsl.cross_check`
share it.

## CI

CI (`.github/workflows/build.yml`) configures every matrix entry with tests
on and builds `editor`. The entries with `tests: true` - Linux Vulkan, the
sanitizer entry, macOS Metal and Windows headless - also build `erhe_tests`
and run `ctest --label-exclude "gpu|editor" --output-junit` through
`scripts/ci_run_tests.py`; the runners have no GPU, and the tests of that set
need no graphics device, so one entry of a platform runs them. Every
entry but the sanitizer one then builds `power_deluxe` and `bfxr`. One Linux entry builds
with Clang under AddressSanitizer and UndefinedBehaviorSanitizer
(`ERHE_USE_ASAN` / `ERHE_USE_UBSAN`, `doc/building.md`) and runs the same
deviceless set with `UBSAN_OPTIONS=halt_on_error=1`, so an undefined
behavior report fails the test it happens in, and `ASAN_OPTIONS=detect_leaks=0`
(leak reports are a separate verdict, not yet enabled); it shares the Vulkan
wrapper's build directory on its own runner and names its results
`build_ninja_linux_vulkan_sanitizers` (the script's optional fourth
argument). The Linux entries report erhe's compiler warnings without
failing the build (`ERHE_WARNINGS_AS_ERRORS` applies to MSVC only). Each suite or shard is bounded to
600 s (the `TIMEOUT` of `erhe_add_test()`) and the ctest step to 30 minutes, so a hung test is reported as a
Timeout and a runaway step ends while the job is still alive. The script
tees ctest's output line by line to a `.log` next to the JUnit file (ctest's
own `--output-log` is written only at exit); both are uploaded, and the log
names the tests that had finished when a step was cut off. It runs the
deviceless tests on all cores of the runner and then replaces each ctest test
in the JUnit file by its cases, so the results read case by case; a test that
failed without a failed case (a crash, a timeout, a sanitizer report at exit)
keeps its own entry with its output, whose last `[ RUN ]` line names the case
that ended it. That ctest step
does not fail its job, so the build badge stays a build verdict: the JUnit
files are uploaded as `test-results-*` artifacts and
`.github/workflows/tests.yml` (triggered when a build run completes)
summarizes them with `scripts/ci_test_summary.py` and gives the tests badge in
README.md. A failed test, a test not run because ctest could not start it
(for example its binary was not built) and a build run that did not succeed, one
with a job that reached its time limit included, each fail the tests workflow; a
build run that a newer commit superseded is not judged; disabled and gtest-skipped cases count as skipped.

The `gpu` tests run in a job of their own, "Linux (Vulkan headless /
lavapipe GPU tests)": the Vulkan tree
(`scripts/configure_ninja_linux_vulkan.sh`; the Vulkan GPU tests open no window,
so no display) builds only the `gpu` test binaries listed above, and runs them on Mesa lavapipe
(`mesa-vulkan-drivers`, `VK_DRIVER_FILES` pointing at its ICD) with
`scripts/ci_run_tests.py --label gpu`. The Vulkan loader and
`VK_LAYER_KHRONOS_validation` come from the latest LunarG Vulkan SDK
(downloaded by the version `vulkan.lunarg.com/sdk/latest/linux.txt` names and
cached per version), with the SDK's library and layer manifest directories on
`LD_LIBRARY_PATH` and `VK_LAYER_PATH`; a check step fails the job unless
`vulkaninfo` lists both lavapipe and the layer, because the GPU test fixture
enables validation only when the layer loads. Every validation error fails
the test it occurs in. Its JUnit file, `build_ninja_linux_vulkan_gpu`,
joins the others in the tests workflow. Tests that need a capability lavapipe
lacks skip, as on any device (`doc/erhe/graphics_test_coverage.md`).

The same job then builds `power_deluxe` and runs `scripts/power_deluxe_verify.py --vulkan-floor --only-zoom --only-tileset`
("The Vulkan floor"). That check has no JUnit file, so its failure fails the job, and the logs of its programs are
uploaded as `power_deluxe-floor-logs`.

Lavapipe converts between sRGB and linear light with approximate formulas (`lp_bld_format_srgb.c` of Mesa, which states an error
of up to 0.42 levels of 255 for a value that is read and written). `--only-zoom` therefore allows the pixels of a fractional zoom
0.92 levels there, rounding included, in place of 0.85: `LLVMPIPE_LEVEL_ERROR`, for that driver alone.

### What runs when

- A push to `main` and a pull request run the fast jobs of `build.yml`: Linux
  OpenGL and Vulkan, macOS Vulkan, Windows OpenGL and Vulkan, the lavapipe GPU
  tests, the Quest APK and the task spawn guard. Of these, Linux Vulkan and the GPU
  job run tests. A newer push cancels the run.
- `.github/workflows/nightly.yml` runs the slow jobs on `main` at 00:17 UTC:
  the sanitizer entry, macOS Metal and Windows headless, which hold the only
  test runs on macOS and Windows and the only Metal build. It calls `build.yml`
  with `jobs: slow`, judges the test results in its own last job, and has its
  own badge; a push does not cancel it. Its job "Editor manual" builds the
  editor on Linux and makes its manual on lavapipe, which fails when the text
  names what the editor no longer shows (`doc/editor/editor.md` "The manual").
- By hand (`gh workflow run nightly.yml`, or `gh workflow run build.yml -f
  jobs=all|fast|slow`; `gh workflow run nightly.yml -f slow=false` runs the job
  "Editor manual" alone): before a release, and after a change that only the
  slow jobs can check, such as one for Metal, macOS or Windows.

### CI caches

GitHub keeps 10 GB of caches for the repository and removes the ones read
longest ago. The workflows keep three kinds:

- Dependency sources (`.cpm_cache` without `vcpkg`), key `cpm-<platform>-<hash
  of CMakeLists.txt and cmake/>`: one per platform, about 2 GB each. Every job
  reads it; the entry with `save_dependencies` (Linux Vulkan, macOS Vulkan,
  Windows Vulkan) writes it on `main` when the hash is new, after removing the old one. A source that only
  another entry or a package build needs is fetched in that job in every run.
- vcpkg packages (`.cpm_cache/vcpkg/archives`), key `vcpkg-<platform>-<arch>-<hash
  of vcpkg.json, cmake/vcpkg.cmake and cmake/triplets/>`: with them a configure
  installs OpenSSL from an archive and does not build it.
- Compiler cache (ccache), key `ccache-<entry>-<run id>`, for the entries that
  build with Ninja on every push: Linux OpenGL and Vulkan, and macOS Vulkan
  (`CMAKE_<LANG>_COMPILER_LAUNCHER=ccache` in the environment). A job reads the
  newest cache of its entry and, on `main`, removes the older ones of the
  entry and saves a new one, also when it ran out of time, so one cache per
  entry exists (0.2 - 1 GB). The GPU test job and the nightly job "Editor manual" read that of "Linux (Ninja / Vulkan)", whose
  tree they build. A build with an empty cache compiles everything, as every
  build did before: the first run after a change of compiler or of the entry's
  options is the slow one. The step "Compiler cache statistics" tells how much
  of a build came from the cache.

The release workflow reads the dependency sources and the vcpkg packages and
saves no cache of its own: releases are too far apart for one to last. Its job
"Manual" uploads its compiler cache as the artifact `compiler-cache-linux`,
kept one day, which "Package Linux" of the same run reads, so the editor and power_deluxe are
compiled once in a run.

## Running

Run from the build directory with about half the machine's hardware threads as
`<n>`; more gives no shorter run:

```bash
ctest -j <n> --output-on-failure                    # everything
ctest -j <n> --output-on-failure -LE "gpu|editor"   # the deviceless set
ctest --output-on-failure -L "gpu|editor"           # the rest, one at a time
```

For one suite or case, invoke the binary directly
(`.../bin/<config>/erhe_<name>_tests --gtest_filter=<suite>.<case>`). A binary
or shard is one ctest test, so an abort in it hides its later cases; rerun the
binary with `--gtest_filter` past the aborting case, or use a tree with
`-DERHE_TESTS_PER_CASE=ON` or `-DERHE_GPU_TESTS_PER_PROCESS=ON` (`GPU_MODE=ctest` in
`scripts/run_graphics_tests_metal.sh` configures one) to get every case's
result.

`check_source_rules` (`scripts/check_source_rules.py`) is the one ctest entry
that reads the sources instead of running them: text encoding, banned
identifiers, paths of one machine, output that bypasses the log. The checks of
`.clang-tidy` are run by hand on the files of a change; no build runs them.

Pick the set by what the change touches. The full suite is for a change to a
shared library that the deviceless suites exercise (`erhe::geometry`,
`erhe::scene`, `erhe::item`, `erhe::math`, ...). A change confined to a
graphics backend (`erhe_graphics/vulkan/`, `metal/`, `metal4/`, `gl/`) or to
`erhe::graphics` itself can only break the suites that bring up a `Device`,
which are exactly the two labels: `ctest -L "gpu|editor"` (the `gpu` label
is one process per binary, about 30 s on an M4 Pro Debug tree, most of it the scene
renderer suite's shader builds; `mcp_server_tests` about 1 minute). The
deviceless suites cannot see a backend change; the build is their check. For a
change inside one backend subsystem, run that subsystem's cases first
(`erhe_graphics_gpu_tests --gtest_filter='Draw_indirect_test.*'`,
`'Gpu_timer*'`, `'Material_set_gpu_test.*'`, the `Gpu_test.*` image cases) and
the labelled set before the commit. A backend change still needs the image
gate of its backend (byte-identical renders against the reference backend,
`doc/editor/render_thread.md` "Metal") in addition to the tests, since the
goldens cover the test scenes only.

`erhe_graphics_gpu_tests` also asserts golden buffers and images. Each run
writes `gpu_test_results/results.json` plus per-test artifacts under the
working directory (or `ERHE_GPU_TEST_RESULTS_DIR`);
`py -3 scripts/gpu_test_report.py gpu_test_results` renders them into a
self-contained `report.html`, and `ERHE_GPU_TEST_UPDATE_GOLDENS=1` rewrites
the goldens instead of comparing. The details are in
[`erhe/graphics_test_coverage.md`](erhe/graphics_test_coverage.md) "Golden
assertions".

Run the OpenGL GPU tests in a Tracy tree (`build_vs2026_opengl`) as well as
in a tree without Tracy, and once one process per case: the Tracy-only code
paths and a fresh device per case exposed OpenGL backend defects a single
process in a plain tree hid. The GPU tests do not log the driver line
(`erhe.graphics.startup`, "GL Renderer") unless that logger's level is
raised, so read the driver from there before assuming one. After a
reconfigure, a Visual Studio incremental link can produce an
`erhe_graphics_gpu_tests` that faults silently calling address 0 at
`--gtest_list_tests`; delete the executable and its `.ilk` and link again.

## Shadow verification

What is measured (requirements, stations, gates G1 to G7, matrices, current
results) is defined in [`erhe/shadows.md`](erhe/shadows.md) "Shadow
verification"; the commands:

- **Library GPU tests** (label `gpu`): `erhe_scene_renderer_gpu_tests
  --gtest_filter=*Shadow*` checks the directional and spot sampling paths,
  both techniques, without the editor (`erhe/shadows.md` "Shadow sampling GPU
  tests"). Run it on Vulkan (`build_vs2026_vulkan`) and on OpenGL
  (the non-ASAN `build_tests` tree); the device's depth convention is logged
  to `logs/log.txt` of the working directory.
- **MCP regression** (label `editor`): `Mcp_test.shadow_head_on_receivers_have_no_acne`
  asserts G1 on `shadow_head_on_floor.glb` and `gi_cornell.glb` with Medium's
  shadow fields and no rasterizer bias; its control
  `..._with_constant_depth_bias` runs the same measurement with rasterizer
  constant bias -4.
- **Gates**: `py -3 scripts/shadow_verify.py` (usage in its docstring) launches
  its own headless Vulkan editor(s) (`build_vs2026_vulkan`, Debug),
  backs up `config/` and restores it byte-exactly, and stops only the editors
  it launched. `--matrix core` (the default, about 40 min on the development
  iGPU), `--matrix pairwise` (about 45 min), the final gate
  `--config "Low,Medium,High,Medium/shadow_technique=distance,Medium/depth_clamp=false"`
  (about 11 min); `--list-configs` prints a matrix, `--station` / `--light` /
  `--config` narrow it, `--root-offset` and `--extra-light` run the placement
  variants, `--save-images failing` keeps the worst image of each failing
  cell, `--shader-variant-path generic_only` measures the generic shaders'
  run-time shadow lookups, `--enforce` exits non-zero on a FAIL. Results go to
  `logs/shadow_verify/<timestamp>.json`. `--self-test` checks the script's own
  ground truth on fixed cases, without an editor.
- **Cost (G7)**: `py -3 scripts/shadow_verify.py --g7 9` times the
  `render_scene_image` forward pass (MCP `get_gpu_timers`) on the `cornell`
  and `contact_blocks` views with the active preset. For a before / after
  comparison, extract the baseline commit with `git archive <commit> | tar -x
  -C <dir>` (no checkout, no branch), configure and build its headless
  editor there in its own build directory (the `get_gpu_timers` tool and the
  timed forward pass have to be present in that tree), and run
  `--g7 9 --editor-root <dir> --editor <dir>/<build>/bin/Debug/editor.exe`
  alternately with the current editor; compare the medians of the same
  view and light.

## Potentially visible set verification

The PVS is mothballed ([`editor/pvs.md`](editor/pvs.md)): no routine or final
pass runs these. Its "Verification" section holds what each gate checks.

- GoogleTest suites and cases use `DISABLED_`. An explicit run uses
  `--gtest_also_run_disabled_tests --gtest_filter=*Pvs_*:*Gltf_pvs*:Cull_lanes.DISABLED_pvs_*`
  on `erhe_scene_tests`, `erhe_gltf_tests`, `erhe_scene_renderer_tests` and
  `erhe_scene_renderer_gpu_tests`.
- The standalone gates `scripts/visible_entries_check.py` and
  `scripts/pvs_verify.py` require `--mothballed`.

## Prepared asset verification

`py -3 scripts/prepared_asset_verify.py --editor <headless editor>` launches
its own headless editors and checks Export, the prepared run and Exports
killed during Ensure and Copy on hand-written scenes in a temporary
directory; what it checks is in
[`editor/prepared_assets.md`](editor/prepared_assets.md) "Verification".
Unit tests: `erhe_asset_store_tests` and `editor_asset_tests`.

## Frame pacing live gate

`scripts/frame_pacing_live_gate.py` launches the windowed editor (frame pacing
does not apply to the headless editor) and samples the pacer
(`doc/plans/frame_pacing_metal.md` "Tools"). Its `--power-save-cycle` option
checks the power save rate cap of `doc/editor/editor.md` "Power save":
through `set_frame_activity_override` it holds the window active, unfocused
and active again, and fails when the unfocused phase is not paced by the
pacer, its frame interval is not the capped cadence, or the cadence does not
return at once and hold:

    python3 scripts/frame_pacing_live_gate.py --editor build/Ninja_Vulkan_Debug/bin/editor --runs 1 --power-save-cycle

It needs `frame_pacing_enforce` true and a tier W or M device; with
enforcement off it reports "not paced" and fails.

## Shader fp16 verification

What is measured (paths, boundaries, gates G-display / G-finite / G-dark /
G-shadow / G-cost, the matrix) is defined in
[`plans/shader_fp16.md`](plans/shader_fp16.md); the commands:

- **Gates**: `py -3 scripts/shader_fp16_verify.py` (usage in its docstring)
  launches its own headless Vulkan editor, builds each station of
  `scripts/creations/creation_26_fp16_test_rooms.py`, sets the low-end
  configuration through `set_graphics_preset` (session-only) and renders the
  fp32 chain and every mask of the matrix per case with `render_scene_image`
  (linear, rgba32f, msaa 0). `--matrix alone|chains|full` or `--mask`
  choose the masks, `--station` / `--case` narrow the stations,
  `--save-images failing` (the default) keeps the reference and error image
  of each failing row, `--enforce` exits non-zero on a FAIL. Results go to
  `logs/shader_fp16/<timestamp>/summary.json`. The device must report
  `Device_info::shader_float16` (Vulkan `shaderFloat16`; every Metal
  device); on Linux with several ICDs set `VK_DRIVER_FILES`; on macOS pass
  `--editor build_xcode_metal/bin/Debug/editor`.
- **G-shadow**: the shadow stations are not part of the test
  rooms; the visibility path (mask 16) is checked on the lit image of
  `creation_25` stations by `scripts/shadow_verify.py --set
  shader_fp16_paths=16` against a mask 0 run (identical G1 - G5 results with
  the hard filter, whose visibility factor is exact in fp16).
- **G-cost**: launch the gates with `--shader-variant-browser <dir>` so the
  lit variants of every mask are recorded, then `py -3
  scripts/shader_analytics.py <dir>` (`erhe/graphics.md` "Mali analytics", "PowerVR analytics");
  the browser's `H` key slot separates the masks, and the registers, spill
  and 16-bit arithmetic share columns are the gate.
- **Unit tests**: `erhe_scene_renderer_tests --gtest_filter=Shader_key_fp16_paths*`
  checks the axis scoping (lit variants keep the mask; unlit, position-pass
  and debug keys get 0).

## Future work

- [plans/graphics_tests.md](plans/graphics_tests.md)
