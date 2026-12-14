# Open items across subsystems

Status: in progress

This plan collects outstanding items that have no plan of their own: known
defects, unverified paths, unbuilt trees and pending user decisions found
while working on other subsystems. Where a subsystem plan already holds the
full item, the entry names that plan. When an item is picked up, it moves
into its subsystem's plan (or is fixed) and its line here is removed.

## Work order

The tasks a session continuing earlier work picks up (`AGENTS.md` "Session
handoff"), the ones to do next first. A task keeps its number when it moves,
and a new task takes the next unused number, so the numbers are not in order.

### Next

Worked in this order. Item 44 is for an Opus model (user, 2026-12-12); item 45
follows it. The windowed check of item 48 is the user's.

- **49.** Outlined, display-scaled text (`erhe::ui::Font`, `Text_renderer`): run the
  full `ctest` and `texture_graph_smoke_test.py`, and `erhe_renderer_gpu_tests`
  on Vulkan, Metal 4 and OpenGL; look at `hextiles` text in a window.
- **48.** Block compression on native Metal: built, CPU and GPU; what remains is the
  user's windowed check, the Windows and Android builds, then the BC7 quality
  experiments (`doc/plans/metal_block_compression.md` "What remains").
- **44.** Texture graph bake cache in editor assets and beside prepared assets
  is built; what remains is the Quest run (needs the headset) and the
  final pass, steps 6 and 7 of
  `doc/plans/texture_graph_memory.md` ("State").
- **42.** Faster tests: one process per suite, headless editor runs, a first
  round of less work per test, `level_tools_verify.py --jobs 3` and its
  docked window layout are built and measured in Debug and Release; next,
  automated runs leave the user's window state out, then its "Next"
  4 - 10 (`doc/plans/test_process_launches.md`).
- **45.** Geometry graph memory and caching: the same for `Graph_mesh` graphs,
  after item 44 ("Editor features" below).

### Ready to start

Needs no user decision and no particular hardware to begin.

- **2.** LOD follow-ups: `doc/plans/lod_gpu_selection.md` step 6 "Results" and
  "Later"; shadow culling in `doc/plans/occlusion_culling.md` "Open".
- **21.** Foliage paint tool (GitHub issue 302): steps 1 - 8 are built and
  committed; step 9 is in progress - read
  `doc/plans/foliage_paint_tool_implementation.md` "9 Final pass" first
  (uncommitted fixes of a coder may be in the working tree, its report in
  `logs/foliage_final_fixes_report.md`). Then the user's windowed test
  and rulings (`doc/plans/foliage_paint_tool.md` "For the user to rule
  on"), then the push.
- **10.** Background scene save follow-ups: `doc/plans/background_scene_save.md`,
  then `doc/editor/scene_serialization.md` "Saving in the background".
- **12.** Audit follow-ups: `doc/plans/audit_2026_09_30_followups.md`.
- **14.** Triangle classification from walkable sample points: a plan to write,
  then build (`doc/plans/navigation_mesh.md` "Triangle classification from
  walkable sample points"; the navigation mesh it reads is built).
- **25.** Level kit level of detail: convert the remaining shapes to the shared
  `detail` parameter, curved ones first, then automatic LOD chains
  (`doc/plans/level_kit_detail.md`).
- **23.** Leaf material follow-ups (textures, baked translucency, ray query
  path, USD): `doc/plans/leaf_material.md`.
- **36.** mango GPU texture compression, on `main`: the open points, the return
  to an upstream mango pin once t0rakka/mango#72 and #73 merge, and the
  worktree cleanup (`doc/plans/mango_texture_compression.md` "Remaining").

### Built, waiting for the user's test or review

- **15.** Level tools: the user's windowed review of the steps built on
  2026-11-18 (`doc/plans/level_tools_implementation.md` "Built"), then the
  push (U58).
- **17.** Level kit connections: every step is built. The user's windowed test
  ("User test (windowed, pending)") and rulings ("For the user to rule
  on") of `doc/plans/level_kit_connections_implementation.md`, and the
  review of design K0. Riders (`doc/plans/level_kit_connections.md` C10, design
  K13) are built and the user verified them windowed; open is the
  review of the choices of ruling L26, and the full verify scripts and
  `ctest` before the push.
- **20.** Level kit surface attachments (GitHub issue 304): every step is built.
  The user's windowed test ("State") and the review of the planner's
  choices ("For the user to review") of
  `doc/plans/level_kit_surface_attachment.md`.
- **22.** Detail blend weight (height blended per vertex weight): every step
  is built. The user's windowed test ("User test") and rulings ("Open")
  of `doc/plans/detail_blend_weight_implementation.md`, then the push.
- **27.** Transparent shadows (tinted light through leaf materials, cutouts and
  glass): built and verified on Vulkan, on in the desktop presets; the
  Metal and Windows runs
  (`doc/plans/transparent_shadows.md` "Verification open").
- **28.** Foliage wind animation: every step is built and the gates pass; the
  user's windowed test and rulings, then the push
  (`doc/plans/foliage_wind.md` "User test"). Working notes:
  `memory-bank/topics/foliage_wind.md`.
- **29.** Terrain: built, tested by the user and through its final pass
  (`doc/plans/terrain_design_2_3.md` "Final pass"); unpushed. The user
  decides the two points at the end of that section and the push.
- **30.** Navigation mesh on terrain: steep ground as an area, a smooth
  automatic border, polygon painting (the Navigation Paint tool), the
  visualization's depth bias and the span tops. All built; the user's
  windowed test is under way, then the user's ruling on the terrain's
  walkability layer and the final pass
  (`doc/plans/navigation_walkable_paint.md` "Build order" and "State on
  2026-11-30").
- **31.** Terrain surface materials, first round (tint and wetness painting,
  macro variation): built on the planner's recommendations (user,
  2026-11-30: "Work independently, i'll review later"); the user reviews
  the answers M1 - M12 and tests windowed, then the final pass
  (`doc/plans/terrain_materials.md` "Build order of the first round").
- **32.** Content placed on a terrain follows the sculpted height: built on
  the planner's recommendations, as item 31; the user reviews the
  answers F1 - F10 and tests windowed
  (`doc/plans/terrain_content_follow.md` "Build order").
- **33.** Simple game: built through step 10; waits for the user's windowed
  test and review of rulings G1 - G10 (`doc/plans/simple_game.md`
  "User's windowed test", "Rulings").
- **37.** Material Maker materials in the Asset Browser: built; the user's
  windowed test is deferred, and one MCP test failure to settle
  (`doc/plans/material_maker_asset_browser.md` "State").
- **38.** Material Maker groups kept on import, parameter expressions, graph
  time: built; the `.usda` round trips (a USD build tree) and the user's
  windowed test remain (`doc/plans/material_maker_import_groups.md`
  "State").
- **39.** Power save as an input of the frame pacer: built, enforcement on; the
  user's test on the Radeon 890M machine remains, including the frames
  over 200 ms seen after focus returned (`doc/plans/power_save_pacing.md`
  "User test").
- **40.** Material Maker parity, node by node: cracked clay matches; the user's
  cobblestones normal-map comparison and a floor / box render check are
  pending; then more .ptex files (`doc/plans/material_maker_parity.md` "Next").

### Waiting for a user decision

Ask the user which to pick.

- **4.** Raster occlusion culling, user decisions first: the step 5 second draw,
  fill cost at the Bistro bench camera, headset per-eye culling
  (`doc/plans/occlusion_culling.md` "Build order" and "Open").
- **13.** Bistro load decisions (step 5 KTX2, step 7c lazy attribute stores,
  geogram colocate serialization, worker release reopen cost):
  `doc/plans/bistro_load_profiling.md` "Status".
- **18.** Kit layout composition (GitHub issue 301): the user's rulings on the
  open questions of `doc/plans/kit_layout_composition.md`, then its build
  order.
- **24.** Level kit shared points: the user's later pick of the deferred joins
  (tower merlons, roof courses, entablature, nut, container, stairs, stone
  lantern): `doc/plans/level_kit_shared_points.md` "Not yet fixed".
- **26.** Level kit normals: the default shading of the rocks, the cliff and the
  land mass, and a review of the other shapes' defaults
  (`doc/plans/level_kit_normals.md` "For the user to decide").
- **34.** HDR and wide-gamut window output: HDR on Linux Wayland needs the
  user's three decisions (`doc/plans/hdr_output.md` "Verification",
  "Open decisions"); then S11 (OpenXR mirror, after `doc/plans/xr.md`
  "Desktop mirror").

### Waiting for hardware

The Quest, the external 120 Hz display or an NVIDIA GPU, as each item or its
document says.

- **1.** Quest session follow-ups: "Quest session follow-ups" below
  (`doc/agents/quest.md` "Bistro scene data on the device").
- **3.** PVS: the Quest wall gate (plan step 8), the bake at 10 cells per frame,
  the other "Open" items (`doc/plans/pvs.md`, `doc/editor/pvs.md`).
- **5.** Metal 4 gates at the external display, then the Metal 3 keep or remove
  decision (`doc/plans/metal_backend.md` section 7;
  `doc/plans/resource_barriers.md` for the barrier leftovers).
- **6.** Frame pacing re-gates: fixed 60 Hz, the display's update granularity,
  MoltenVK fullscreen (`doc/plans/frame_pacing_adaptive_sync.md`
  "Verification").
- **7.** Quest 3 performance (needs the headset): `doc/plans/quest_performance.md`;
  the Bistro configuration sweep continues its "Next configurations" list.
- **8.** Quest fragment shader, the mobile shading variant (needs the headset
  for the device gates; the desktop gates run headless):
  `doc/plans/quest_fragment_shader.md` "Build order".
- **11.** Scene round-trip device loss (needs the NVIDIA GPU):
  `doc/plans/scene_roundtrip_failures.md`.
- **19.** Worker executors: built and measured on desktop
  (`doc/plans/worker_executors.md` "State" and "Remaining"); the Quest
  measurement waits for the headset.
  Curve hover gizmo (U62 - U65) waits for the
  user's windowed review; its last commit (the miniature scale) is not
  built.

### On hold until the user asks

- **9.** Prepared scene phantom shadow (Intel ANV ring-mode indirect draws;
  user deferred the minimal repro, start only when asked):
  `doc/plans/prepared_scene_shadow_phantom.md`.
- **16.** Level tools and curves: the "On hold" steps of
  `doc/plans/level_tools_implementation.md` "Next steps" and the "Steps" of
  `doc/plans/curves.md` wait for the user to make them active.
- **35.** Analytic 3D SDF nodes in the geometry graph, with the raymarched
  preview: phases 1 - 8 built (8b is `doc/plans/geometry_graph/nanovdb_preview.md`);
  phase 9 (material ids) is future work (`doc/plans/geometry_graph/sdf3d.md` "Execution").
- **43.** Retire `doc/plans/level_kit_texcoords.md` (all units done, the user
  deferred this 2026-12-12): conventions, mechanism and checks into the
  subsystem documents, its "left for later" list into this file, code
  comments repointed, the plan deleted.

## MoltenVK retirement

The user ruled on 2026-12-05 that MoltenVK no longer needs to be supported
(`doc/agents/macos.md` "Vulkan drivers"). About thirty documents still
mention it (plans for frame pacing, the Metal backend, PVS and others,
`doc/erhe/vulkan_backend.md` "Portability subset"), Work order item 6 names
MoltenVK fullscreen, and the code keeps its MoltenVK-only paths (the
portability subset). Whether to sweep the documents and remove those paths
waits for the user.

## Quest session follow-ups

- The headset pick path of the raymarched SDF (`Headset_view::update_id_render()`
  and `update_hover_with_id_render()`, commits 19935954a and feb1c50e7) is
  not compiled on macOS (no OpenXR): build an OpenXR tree (Windows, Linux or
  the Quest) and hover an SDF with the controller ray.
- Storage buffers per fragment stage: the standard layout's fragment stage
  declares nine storage buffers since the SDF raymarch variant gave binding
  5 the fragment stage (`doc/erhe/shader_variants.md` "SDF raymarch"). Log
  `maxPerStageDescriptorStorageBuffers` at device init on the Quest and
  confirm it is at least nine.
- Worker executors: the acceptance runs of `doc/plans/worker_executors.md`
  W8 on the Quest (needs the headset and the executors built), to set the
  device's background thread count default.
- `origin/lod` is stale after its rebase onto `main`: force-push or delete
  (user decision).
- Re-pose `config/editor/benchmark_bistro.json` for the upright Bistro (the
  source rotated -90 degrees about X); the street benchmarks follow the
  scene's camera animation and need no pose of their own.
- The Bistro street path (`benchmark_bistro_street_90.json`) runs GPU-bound
  at about 36 fps on the Quest with the headlamp as the only light (eye pass
  22 ms median, 36 ms in its heaviest second at 2 - 3 s): the heavy section
  is fragment work from overdraw at the bistro corner (desktop count: 8.3
  rasterized and 2.7 shaded fragments per covered pixel against 2.4 / 1.5 in
  the light section; 114k alpha-tested triangles in view), with the shader
  ALUs 30 % utilized and a 45 % vertex fetch stall. Candidates: front-to-back
  opaque order, less alpha-tested foliage in view, or a path that keeps the
  camera out of the corner.
- World-space pieces are built (`world_piece_extent`, commit of
  2026-11-08 evening): Bistro corner pose, world-space form, opaque pass
  triangles 267k (whole primitives) -> 71k (8 m) and 65k (5 m), rasterized
  fragments per covered pixel 6.75 -> 6.16 / 5.89, shaded unchanged (2.4),
  cull check 0 mismatches, no visible cracks at the corner (screenshots of
  the three extents differ in under 0.1 % of pixels;
  `doc/erhe/primitive.md` "Pieces"). On the Quest (2026-11-08 21:22 -
  21:27, street path at 90 Hz, headlamp, each extent twice, one input
  hash; `doc/reference/quest_bench_runs.md`) pieces are slower: whole
  primitives 33.6 fps (XR multiview 25.0 ms median, 457 draw-list entries
  after load), 8 m 25.7 fps (31.3 ms, 1388 entries), 5 m 21.2 fps
  (37.4 ms, 2294 entries); the shadow pass grows too (2.2 -> 2.4 / 3.1 ms).
  The desktop triangle saving does not pay for the extra draws and the
  split vertices on the Adreno; find out which (per-draw cost, or binning
  of more, smaller draws) before splitting further.
- Metal counts overdraw per sample under MSAA
  (`doc/plans/overdraw_visualization.md`).
- The right trigger still selects while travelling.
- An APK update (`adb install -r`) keeps the `config/` and
  `res/editor/assets/` copies the first launch migrated to the writable
  directory (`main.cpp`, `erhe::file`), so new defaults and
  `config/editor/mcp_tools.json` reach the device only through a clean
  reinstall: an updated editor logs "tool 'set_headlamp' has a handler but
  is missing" (2026-12-03). `mcp_tools.json` describes the build and is
  not user state; decide which files are migrated and when they refresh.

## Prepared assets

Plans: `doc/plans/prepared_assets_design.md` (D8 per-step "Open" notes),
`doc/plans/prepared_assets.md` (R numbers). Behavior:
`doc/editor/prepared_assets.md`.

- `scripts/prepared_asset_bistro_verify.py` compares its images with the
  editor's LOD preset (2 of 32 fail on the Mac's Medium preset, LOD on):
  turn LOD off for its images as `prepared_asset_verify.py` does.
- Build and test the Metal and Windows trees (the Linux OpenGL editor and
  the Quest APK build, 2026-12-04); D8 step 15 dropped
  `<filesystem>` includes from `buffer_info.hpp` and `mesh_optimizer.hpp`,
  which other trees may have relied on transitively. `erhe::asset_store` is
  unbuilt on MSVC.
- `mcp_server_tests` (windowed) is unrun since the prepared-asset work.
- `pvs_verify.py --sections streaming` opens a saved scene, which holds no
  PVS any more; the case converts to a prepared run.
- An open scene does not load the PVS item of its editor asset.
- Prefab templates and imports do not load from items.
- A template stub material from a missing container is not detected.
- Bake World-Space Meshes does not read dependency files first.
- The viewport toolbar Mesh form combo is not driven by an automated check.
- The Export camera (session-only) is unverified interactively; a click on it
  may queue a selection operation.
- Export has no cancel (`Scene_save_service` has none).
- On Windows, renaming over a prepared asset that a prepared run holds open
  fails the Export (documented, not run); deleting a prepared asset while a
  run holds it is untested.
- The editor asset's `-wal` / `-shm` files remain after SIGTERM; a clean quit
  is unchecked.
- The window between the open's compatibility check and the load is not
  re-checked against a concurrent Export copy.
- The same source imported twice gives duplicate uids in the scene (the
  writer resolves them).
- A soup that does not prepare always shows as missing in the status.
- Graph-made meshes in the Scene item are untested.
- The USD refusal of Export is untested (no LightUSD build).
- The Basis encoder is scalar; its time on large PNG textures is unmeasured.
- Old files whose textures were named only via `ERHE_texture_ktx2` open
  without an image.
- Existing erhe-saved scenes whose settings are all defaults open with a copy
  of the editor's export settings; verify Prepare and Export on one.
- The `git stash` entry with the `ERHE_pvs` column rewrite is superseded;
  drop it when the user agrees. `doc/plans/prepare_pvs_export.md` is
  superseded except its "Established" section.

## Editor defects found in passing

- `editor_level_tests` `Kit_texcoords.limits` fails on macOS arm64, Debug
  (2026-12-13): the scallop shell (`nature.shell form=scallop ribs=12 seed=4
  shading=smooth`) passes check K6, which the test pins as a known failure.
  A float difference between the platforms is the likely cause; not looked at.
- A scene row's context menu in a docked Scene Hierarchy window closes in
  the frame it opens, while a foliage stroke is held, once the
  `level_tools_verify.py` group "Level Kit window foliage brush" has run in
  the same editor (`--mothballed --groups "Level Kit window foliage
  brush,foliage tool"`, step 9); alone it stays open. Cause not found.
- In one editor, `level_tools_verify.py --groups "anchor snap,foliage
  flag,Level Kit window foliage brush"` fails: the Brush tool's hover does
  not follow the second pointer move. What "anchor snap" leaves behind is
  not in `editor_state()`.
- A Debug editor is busy about 10 s on four chained `catmull_clark` steps
  on eight boxes: MCP requests queued meanwhile expire ("dropped expired
  'close_scene'") and `reset_editor_state` times out with scenes left
  (2026-12-07). `Mcp_test.scene_close_and_reset_with_mesh_operations_and_import_in_flight`
  chains three steps, which a Debug editor serves in time.
- Injected pointer input does not reach the viewport in the windowed
  OpenXR Debug clang build on Linux (2026-12-12, level kit texcoords D2):
  `scripts/level_tools_verify.py` loses the kit preview after its Alt +
  right click (8 checks; again in D2B on 01f579135, where the three
  `Mcp_test` input cases `injected_pointer_click_selects_the_mesh_under_it`,
  `mouse_wheel_over_a_viewport_zooms_the_camera` and
  `mouse_drag_on_a_transform_handle_moves_the_selection`, failing in D2,
  passed). The three `Mcp_test` cases fail while the working tree's
  `desktop_windows.json` hides `Viewport_window 1` and pass in a working
  directory with the committed config (2026-12-12). Suspect for the script: the
  fly camera's relative cursor hold after Alt + right, a real SDL warp in a
  windowed build (`fly_camera_tool.cpp`, `sdl_window.cpp`).
  The script passes whole with `--headless` (2461 checks, 2026-12-12).
- Two imports of `00061_forest_ground.ptex` (1199 nodes, about 6.6 GB of
  VRAM each) in one scene exhaust a 12 GB GPU and the editor aborts with
  `VK_ERROR_OUT_OF_DEVICE_MEMORY` instead of refusing the import or the
  bakes (2026-12-07, Material Maker groups final pass).
- `Mcp_test.get_async_status_reports_background_work` failed once in a
  full `ctest -L "gpu|editor"` run on `build_xcode_vulkan` with
  KosmicKrisp (2026-12-07, mango merge): `background_idle` stayed false for
  its 60 s; it passed alone, in two runs of the `Mcp_test` group and in
  the next full run. The busy owner was not captured (no
  `--output-on-failure`).
- A geometry graph output node given the material name "Titanium" in a
  new scene resolved to the Default Scene's Titanium, not the new scene's
  (seen 2026-12-06 while fixing the scene-close courtesy unload; suspect
  `Material_reference_parameter` name resolution across scenes).
- The Material Maker import survey times out on the largest site graphs
  (site ids 1105, 1181) in the Debug Metal build: frames are
  GPU-bound (`wait_for_frame_gpu_completion`, 5 s main loop stalls), not
  hung; not yet measured in Release.
- `Device_impl::create_graphics_pipeline` (Vulkan, `vulkan_device.cpp`
  595 - 617) stores `m_pipeline_map[hash]` without a re-check, so two
  threads recording encoders at once would leak a `VkPipeline`; the
  compatible render pass had the same pattern (fixed by the texture graph
  K4b).
- Loading a glTF scene with materials logs "property 'motion_mode': object
  is sealed" errors (five in a full `texture_graph_smoke_test.py` run, the
  first right after "Processing 18 materials" of `cross_slot_bad.glb`);
  present on `game` before the texture graph E8 change.
- The tasks of `Sdf_raymarch_renderer::request_variant()` and
  `request_caster_program()` build pipelines without a
  `Scoped_worker_context`, which OpenGL needs on a worker thread (Vulkan,
  Metal and the null device do not); found by the texture graph E8 scout.
- A Graph Texture (`create_graph_texture`, bound with
  `set_material_texture_source`) as a material's base color renders flat
  gray in `render_scene_image` on an SDF and on a mesh sphere, although
  `get_scene_textures` lists the baked texture.

- Loading the default scene logs `property 'motion_mode': object is
  sealed` (`erhe.property.log`) during the glTF physics import.

- `Forward_renderer::prewarm_standard_variants()` sets no DDGI, lightmap
  or flat draw color axis, so its keys differ from the runtime keys when
  DDGI or a lightmap is active (`doc/erhe/shader_variants.md` "Environment
  key").

- A USD scene save writes every library material but only the textures a
  material slot names by source file: an unused library texture is lost
  (`doc/editor/scene_serialization.md` "Library" covers glTF only).

- An editor a verify script launches from the repository root writes the
  same `logs/log.txt` as a windowed editor the user runs there, and
  truncates it at its start; the scripts need a log path of their own.

- "GPU timer slot pool exhausted" warnings are logged when a third scene
  is open (seen in `scripts/terrain_verify.py --only-save`, whose
  field-less meta check scans terrain log lines only because of them).

- Foliage Paint tool: its stroke commands become the active mouse command
  at the first pointer motion, not at the press. A left press after a right
  press whose remove stroke was refused begins a paint stroke that the
  first motion ends, and Escape before the first motion goes to
  `Logs.toggle_pause`. The Terrain tool activates its stroke command at the
  press (`doc/editor/terrain.md` "Terrain tool"); the same change applies.

- Box3D: `ICollision_shape::get_penetration_depth()`
  (`box3d_collision_shape.cpp`, used by `find_overlaps()`) has not been
  compiled or run (no Box3D build tree on the machines used).
- Curves: the USD save's warning for a Curve node (`doc/editor/curves.md`
  "USD") has not been compiled; the build trees use
  `ERHE_USD_LIBRARY=none`.
- A rigid body on an animated node rewrites the node's base transform
  each physics step, conflicting with the animated layer (seen
  2026-09-12; not checked since).
- Material Design icons `ICON_MDI_LINK` (U+F0337) and `ICON_MDI_BRUSH`
  (U+F00E3) were seen rendering blank in the item tree (feature icons);
  check the glyph range built in `imgui_renderer.cpp`
  (`ICON_MIN_MDI`..`ICON_MAX_MDI`, `ImWchar` width).
- Four viewports exhaust the Vulkan GPU timer pool (`s_max_gpu_timers` =
  128, `vulkan_device.hpp`): "GPU timer slot pool exhausted" warnings
  follow and the extra timers are inert.
- A mouse drag that is active when its tool loses priority keeps the mouse:
  `Commands::on_mouse_button_event()` skips bindings whose host is disabled,
  so the release never reaches the command, it stays Active and
  `m_active_mouse_command` is never cleared; every later mouse command is
  refused. `Physics_tool` does not inactivate its drag command on priority
  loss, `Weight_paint_tool` ends its stroke but leaves the command Active.
  Reproduce: Weight Paint tool, left drag, a hotbar key, then release. Found by reading; the fix belongs in `erhe::commands` (a held
  command whose host is disabled is made inactive).
- `Mesh_operation::make_entries()` holds the scene's `item_host_mutex` for
  the whole geometry computation of an async mesh operation, so the main
  thread stalls in `flush_draw_lists` while it runs (five chained
  Catmull-Clark steps on eight boxes time out an MCP request in a headless
  Release run). The lock should cover the reads of the scene only
  (`doc/plans/worker_executors.md` D5.5). Found at worker executors step 3.
- Scene close under running tasks has had no thread sanitizer run: the
  sanitizer tree is not built on the Linux machine (disk), and its editor is
  windowed. The scenario is the `mcp_server_tests` case
  `scene_close_and_reset_with_mesh_operations_and_import_in_flight`.
- Kit pieces refresh over frames after a load (`doc/editor/level_tools.md`
  "Persistence"); three edges of that window remain. A parameter edit made
  and undone before the piece's turn leaves the piece without its brush
  (undo restores the loaded mesh and no brush placement, and the queue has
  passed it), and a copy made in the window is not queued; Level Check then
  reports it until the scene reloads. The navigation item installs when the
  last piece is refreshed and replaces a navigation clear or settings edit
  made in the window. The raytrace kickoff of the open still works on the
  loaded primitives that the refresh replaces (worker time only).
- Mirroring a registered mesh at run time is fatal: `set_node_transform` with
  scale [-1, 1, 1] on a placed kit piece, or `level_place_pieces` under a
  mirrored parent, logs "Runtime negative-determinant flip on registered mesh
  ... not supported in initial scope" and `Draw_list_scene::flush_pending()`
  (`draw_list_scene.cpp`) asserts `observed_negative_determinant ==
  object.negative_determinant`. A mirrored kit piece's snap to surface has
  unit tests only until this is fixed (`doc/editor/level_tools.md` "Surface
  placement").
- A headless Metal Debug editor once stopped in the render thread's "tick:
  submit + end_frame" (watchdog "Main loop STALLED") during the persistence
  group of `scripts/level_tools_verify.py` (2026-11-18, step 79 work); the
  re-run passed. Not reproduced.
- Importing the same erhe glTF twice into one scene keeps the file's node
  uids (`resolve_object_uids` in `gltf_fastgltf.cpp`), so two live nodes
  share each uid; uid-keyed lookups across them are ambiguous (kit
  attachments treat such a uid as dormant / inert).
- Collision under scale, what remains (`doc/editor/physics.md` "Collision
  shapes follow the node's scale"): a brush of a density other than the
  default writes the mass of its placed volume, which a later scale change
  does not follow; a body loaded from a scene saved before 2026-11-16 keeps
  the explicit mass its brush wrote then. An implicit imported collider on a
  node without a mesh, or a compound with a rotated child, under a scale the
  backend cannot take, gets the nearest valid scale with a warning. The
  Box3D backend's `set_collision_shape()` and the shape scale paths have not
  been compiled or run (no Box3D tree on the machines used).
- Derived walkability at other level lengths: the derive ranges of six built
  kit shapes are stated in modules or wall heights while their walkability
  checks use the agent's fixed size, so at other level lengths derived
  values fail the check (`editor_level_tests`
  `Kit_derive.derived_values_are_accepted_and_walkable_at_other_level_lengths`
  leaves them out by name and records the counts; of 300 seeds): at module
  0.5 m and wall height 2.5 m the wedge 97, stairs 97, floor slab 141, arch
  150, land mass 21, shore 21; at module 1 m, wall height 2.4 m the arch 79;
  at module 2 m, wall height 2.4 m the arch 54; at module 0.25 m nearly all.
  The torii and the tower state their agent-bound sizes in meters
  (`doc/editor/level_kit_shapes.md` "Derive ranges").

- `erhe::raytrace` hit filters (`doc/erhe/raytrace.md` "Hit filters"): the
  tinybvh and embree paths are verified only by `erhe_raytrace_tests` in
  macOS arm64 Debug scratch builds (tinybvh 55/55, embree 36/36 without the
  `Hierarchy` tests, which abort in Embree's instance stack on nested
  instances); the editor has not run on either backend.
  `scripts/test_raytrace_all_backends.bat` covers the backends on Windows.
- A runtime flip of a registered mesh's world determinant to negative (a
  node scaled through zero to a negative scale: `set_node_transform`, a
  scale gizmo drag) aborts a Debug editor on the `ERHE_VERIFY` in
  `draw_list_scene.cpp` `flush_pending()`
  (`observed_negative_determinant == object.negative_determinant`); the
  draw list supports the flip only at registration.
- `scripts/level_test_session.py` (the hand-off script of
  `doc/agents/editor_runs.md` "Handing the editor to the user") has not been
  run end to end: it was written on 2026-11-15 while the user's editor was
  open, and only its read-only queries were checked against that editor. Run
  it at the next hand-off and fix what fails.
- The Save Scene warning "glTF export: reference material 'Rendertarget
  Node' has no file-scope asset key" (after the Hotbar's rendertarget node
  entered the scene) did not appear in 5 saves of
  `scripts/terrain_verify.py --only-surface` on 2026-11-29. After one
  `--only-place` run of `scripts/level_tools_verify.py` without it, remove
  its two warning filters (the surface group's `PAINT_KNOWN_WARNINGS`,
  the place group's `unrelated` list) and this line.
- Scene geometry hides the desktop Hotbar: the quad sits 0.7 m in front of
  the hovered view's camera at the bottom of the view, and with the camera
  low and looking level that spot is below the floor. Seen 2026-11-28 in
  the Default Scene (camera at height 0.30 m, quad at y -0.09 to -0.07,
  floor top at y -0.001; a screenshot showed only the top sliver of the
  icons; raising the camera brought the Hotbar back). Next: confirm the
  depth state of the "Rendertarget view anchored" pass
  (`app_rendering.cpp`), then draw the view-anchored Hotbar without the
  depth test on desktop; under OpenXR the Hotbar is an object in the world
  and keeps the depth test.
- SPIRV-Tools `MergeReturnPass` aborts in a Debug editor (assertion in
  `Instruction::unique_id()` from `UserEntryLess` during a def-use update in
  `MergeReturnPass::BranchToBlock`), reached from the shader statistics job
  (`Shader_session_programs::run_stats_job()` -> `make_report_stage()` ->
  `optimize_spirv()`). Seen once, 2026-11-15; the shader is not identified.
  Same signature as KhronosGroup/SPIRV-Tools issue 6711 (open); the pin
  already holds the one merged fix (PR 6885). Next: capture the module that
  triggers it.
- `Hit::normal` points outward for mirrored instances since the hit filter
  work, which changes the PVS baker's front / back tests for scenes with
  negative-determinant nodes: re-check the PVS reference hashes
  (`doc/editor/pvs.md`) on a scene that has such nodes.
- With `load.async_gltf_load` off, a failed synchronous load is not
  recorded in `Asset_manager::get_failed_loads()` (Operations and MCP
  `get_async_status` report nothing for it).
- Quest: a launch with no scene aborts in `scene_view.cpp:332`.
- Quest: `render_scene_image` crashes (SIGSEGV in
  `Render_pass::start_render_pass` from `Shadow_renderer::draw` in the capture
  chain), also with a plain glb.
- Quest: the device's writable `mcp_tools.json` is the copy made at first
  install and goes stale.
- Three Scene Hierarchy MCP tests failed on one machine (suspected: the
  ini's Scene Hierarchy height 37); `ctest -L editor` passes in full on
  macOS at 3b181b4f4; re-check on Windows.
- A `Graph_texture` destroyed on the render thread (the main-thread VERIFY of
  `Asset_manager`, seen in a `scene_roundtrip_verify.py` run on Windows) does
  not reproduce on macOS (Metal headless, glTF + USD legs, editor exit);
  re-check on Windows.
- The id renderer's region-scan readback sometimes returns 0 entries
  (`gate_id.py` JSON varies run to run).
- macOS: with the Vulkan SDK `setup-env.sh` sourced, SDL's Cocoa surface
  creation gets MoltenVK's `vkGetInstanceProcAddr` and every GPU test and the
  editor segfault (not fixed in code). Measure the editor's SIGTERM exit on
  macOS: exit now waits only for the running shader stats jobs
  (`doc/editor/shader_analytics.md` "Session programs").
- Mesh editing: no weld after an in-place edit; per-facet texcoords with
  seams keep no LOD chain; a reparent that changes only the carrier is not
  re-resolved.
- fp16: the first render after a variant switch is an outlier in the chains.
- Snap to surface, unverified: a base-point line that passes exactly
  through an edge shared by two triangles (a base center over the diagonal
  of a slab) may miss both triangles, so that line sees no surface there
  (`find_surface_placement()`, `doc/editor/level_tools.md` "Surface
  placement"). Check with a unit test of the bvh backend's triangle test.
- Snap to surface, unverified: under a parent with non-uniform scale a
  rotated child's local transform has shear, which the stored translate /
  rotate / scale drops, so the child lands off its planned pose
  (`plan_surface_snaps()`; `level_snap_to_surface` records an operation
  whenever a place is found, so a node that does not move can shift).
- Kit pieces: a Paste Properties (or raw write) of another shape's
  `Kit_piece.shape` / `Kit_piece.parameters` changes the record without
  rebuilding the mesh, so the mesh and the record disagree.
- Kit pieces: `set_item_style` and `set_prefab_template_property` can
  carry `Kit_piece.connectors_enabled` / `Kit_piece.disabled_connectors`
  values without the write check of `check_connector_switch_write()`.
- Kit layout outlines: removing a whole Scope that holds materials does not
  drop the outline cache (`Level_kits::on_scene_materials_changed()` runs
  only when a Material itself is the inserted or removed item), so a layout
  naming such a material keeps its outline until its next value change.
- Deleting a selected node with a rigid body and undoing the delete logs
  "node <name> already in physics disabled nodes"
  (`Scene_root`'s selection handling in `scene/scene_root.cpp`): the
  restored node is still listed as acquired by the selection.
- A bot blocked by another bot reports `stuck` and stays until its next
  planning event (`doc/editor/character_controller.md` "Bots"); in a
  round the game's rules give it the player's position again after each
  stuck time, outside a round nothing does. Local avoidance is in
  `doc/plans/simple_game.md` "Later".
- The navigation mesh may join a ledge in (`max_climb`, `max_climb` + the
  cell height], which the character does not climb; a bot sent over one
  ends `stuck` (`doc/editor/character_test_level.md`).
- Kit shapes: `nature.hill` takes at most 60 segments (the triangle ceiling
  binds at every in-range value), so a piece saved with 61 - 64 segments
  no longer reads its parameters; for the user to rule whether such pieces
  read clamped.

## Interactive checks for the user

- Compressed texture graph bakes at a distance, on a hardware GPU
  (`doc/editor/graph_texture.md` "The mip settings", "Normal variance into
  roughness"): the look of each mip filter, and of "Normal to roughness" at 0,
  1 and 2. The Windows / MSVC and Android builds of the mip filters
  (LANCIR's SSE2 and AVX paths) are not done either.
- USD features verified headless only (Asset Browser import / save,
  references and instances, styles from class prims, variants, skinning,
  graphs, folders, physics, animation, DrawModes):
  `doc/plans/usd_compatibility.md` "User checks (windowed, pending)".
- Property system: the windowed checks of the 2026-09 property work
  (`doc/plans/property_system.md` "Interactive checks not yet made").
- Input Bindings window in the windowed build: the feel of the capture
  modal, real keyboard chords, and the Edit Input Bindings button under
  Settings > User Interface (`doc/editor/input_bindings.md`).
- Cross splitter of the four view: mouse feel, the ResizeAll cursor, and
  the "Cross splitter" dock menu toggle (`doc/erhe/imgui.md`).
- Ctrl+A select-all in the Scene Hierarchy and the Asset Browser,
  windowed.
- Physics: a gizmo mouse drag of a jointed body in the windowed build (the
  right-drag is verified; `doc/editor/physics.md`).
- Viewport context menu (`doc/editor/windows.md` "Viewport context
  menu"): the Level Kit entries placing at the hovered point, and a
  windowed run. For the user's review, the orchestrator's choices: Create
  and Paste parent under the target item; the viewport menu has no
  Rename; a Bone is not placed.
- Kit item drag and kit slots (`doc/editor/level_tools.md` "Dragging a kit
  item", "Kit slots"): checked headless only (`level_tools_verify.py
  --only-kit-drag`, `--only-kit-slots`); the windowed drag from the Level Kit
  window into a viewport and onto Inventory slots, and the load of saved kit
  slots from `user_state.json` in a normal session, have not run by hand.
- Geometry Spreadsheet: the hovered row's highlight in the viewport
  (`doc/editor/geometry_spreadsheet.md` section 5); the headless camera could
  not show it.
- Content edge lines on the vertex-shader ribbon (`content_line_ribbon.vert`,
  `doc/erhe/scene_renderer.md`): the skinned variant (a posed skinned mesh's
  edge lines follow the pose) and the multiview variant in the headset have
  not run.
- Viewport review: light visualization (spot cylinder, directional light at
  the vanishing point, light picking); the headset runtime of these is
  untested.
- Headset: worn visual check of the draw-list path; headset per-eye passes
  of the shadow-texel visualization barrier path.
- Render thread step 6: headset overlap verification and the windowed pacer
  check; then the user decides on merging (`doc/editor/render_thread.md`).
  `xrEndFrame` queue access stays outside the device queue mutex until then;
  headset hover entries are still read in the render phase.
- LOD window interactive pass; LOD testing in the headset.
- Mesh modeling user-interactive checks (`doc/plans/mesh_modeling.md`).
- Rigging: stiffness and the Phase 1 feel questions; the deferred interactive
  items (IK settings slice, pole picker and angle rows, live drag with pole,
  Move tool Effector Orientation combo, chain / root / pole visualization
  during drag) (`doc/plans/rigging/interactive_test_pass.md`).

- Texture graph, windowed: the point-list widgets (drag, double-click add
  and remove, lattice size; `doc/editor/texture_graph.md` "Point-list
  parameters") and a lit `normal_map` (the handedness of Material Maker's
  normal convention, "Material output"; the tangent convention was fixed
  2026-12-11, `doc/plans/material_maker_parity.md` "Next").
- Level tools, windowed Metal: a path stairs control point drag shows no
  stale staircase geometry (the mesh upload order is verified headless
  only).

## Performance and measurement

- Threaded rendering against its design: capture the benchmark scenes with
  Tracy and compare what each phase does (thread, overlap, where the waits
  sit) with `doc/editor/render_thread.md` sections 2.1 - 2.7, 3.3 and 3.4;
  report and propose improvements before building them
  (`scripts/render_thread_bench.py --tracy`, `scripts/tracy_zone_summary.py`).
- Layout nodes recompute only when there is a need. `Layout_system::update`
  recomputes every layout every frame (`doc/erhe/layout.md`); it shall run
  a layout when a `Layout` value of the node or of a child changes, when
  the child list changes and when a child's measured content changes, and
  do nothing in a frame without such a change.
- GPU memory on Bistro after Generate LODs (2026-11-09 out-of-memory abort on
  a 12 GB card): the mesh vertex pools held 5.9 GB in 352 blocks of 32 MB
  (index pools 384 MB), about 5 - 7x what Bistro's 3.8M level-0 + 3.0M LOD
  triangles should need. Find what holds the vertex pool space: per-pool
  `get_memory_usage` used / free bytes before and after `generate_lods`
  (MCP), whether the original and optimized variants and the replaced
  Buffer_mesh variants each keep full vertex copies. The out-of-memory log
  (`Device_impl::log_memory_state_at_allocation_failure()`) gives each
  allocator's blocks.
- `Ring_buffer_pool` (`erhe_graphics/ring_buffer_pool.cpp`) has no upper
  bound: while frames lag it creates a spill buffer sized to each request
  (the content edge lines spilled 1.7 GB in seconds before they moved to the
  vertex shader). Decide whether the pool needs a cap or back-pressure.
- Bistro load decisions (`doc/plans/bistro_load_profiling.md` Status): KTX2
  transcode (step 5), lazy attribute stores (step 7c; about 1.3 GB of empty
  stores, blocked by store sharing between `Mesh_attributes`), geogram
  colocate serialization, reopen during payload release contending on the
  heap; import completion follow-up.
- Quest VmHWM is CPU heap; the stored raytrace data (about 362 MB) is the
  next candidate (lazy raytrace).
- Quest: binning is unmeasured (needs metavr); the lit fps gap against
  `doc/plans/pvs.md`; heavy-scene edge line compute (about 39 ms of the GPU
  frame) and the default color pass (grid 2 ms, shadow math)
  (`doc/plans/quest_performance.md`).
- Bistro GPU, found and not fixed: alpha-tested casters cast no shadows
  (`shadow_renderer.cpp` opaque primitives only); Bistro image run-to-run
  nondeterminism; the selection stencil mask writes depth-only full quads for
  alpha-tested meshes; windowed viewport is 27 % slower than headless at the
  same size; windowed tier-M deadline offset estimate (11.7 - 12.7 ms) against
  calibration (9.62 ms).
- Robust BVH traversal of the bvh backend's BLAS: cost unmeasured.
- Render thread: the CPU-bound measurement on a lower-floor GPU (user; NVIDIA
  driver hang risk); the frame-pipelining gain is untested on the iGPU.
- Shader fp16 open questions (`doc/plans/shader_fp16.md`): P1 roughness in
  fp32, sharp metal silhouette pixels, R3 for spot and point lights.
- Overdraw visualization: Metal, GL and the mode-off gates are unverified
  (`doc/plans/overdraw_visualization.md`).

## Culling

Plans: `doc/plans/culling.md`, `doc/plans/occlusion_culling.md`.

- User decisions: occlusion culling on by default; the step 5 second draw;
  the fill cost of large near boxes (screen-size threshold or hierarchical
  Z); an occlusion view for the headset's union frustum view.
- Survivor tracking is purpose-wide; color passes on the CPU path patch
  records per pass; a selected node makes the draw lists change every frame;
  the draws scene runs as one job.
- `cull: none` doubles the occlusion pass's fragments.
- KosmicKrisp: 3 - 8 pixel 1-LSB differences in selected image cases.
- GL and Metal are not run for the record indexing and GPU shadow command
  paths.

## Graphics backends and frame pacing

- astc-encoder: `astcenc_context_alloc()` rewrites global tables that other
  encodes read at the same time (nine ThreadSanitizer reports of the graph
  bake encodes, 2026-12-13; the glTF decode workers can meet it too). The
  values written are the same, so the output does not change; it needs a
  change in the library, or contexts made once.
- Metal 4 gates at the Dell (pacing cached vs fresh, Metal 4 vs Metal 3,
  fullscreen re-gate on the Dell and ProMotion), then the Metal 3 keep or
  remove decision (`doc/plans/metal_backend.md` section 7).
- Barrier leftovers: Vulkan tracked-layout VERIFY, intra-dispatch barrier
  cleanup, the Metal 4 drawable wait tail
  (`doc/plans/resource_barriers.md`).
- In-place uploads in `doc/plans/mesh_memory.md` keep their write-after-read
  gap.
- Metal: `MTLBinaryArchive` (audit item 18).
- KosmicKrisp: after a GPU command timeout (`MTL_COMMAND_QUEUE_ERROR_TIMEOUT`,
  `VK_ERROR_DEVICE_LOST` from `kk_queue.c`) `vkWaitSemaphores` with an
  infinite timeout never returns (`kk_timeline_wait`), so the editor hangs
  in `acquire_frame_slot` instead of aborting; SIGTERM does not end it
  (2026-12-06, a 2048 x 50 texture graph iteration zone in one command
  buffer). To report to Mesa.
- Vulkan on Mesa (RADV, Radeon 890M):
  `Fragment_invocation_capture_test.counts_per_pipeline_bind_range` reads
  a quarter of the expected fragment shader invocations (64 for 256, 4 for
  16, 1 for 4), so `erhe_graphics_gpu_tests` fails under `ctest` there.
- MoltenVK: the SPIRV-Cross inline-precise-helper fix needs an upstream PR
  and release (`doc/plans/apple_gpu_shader_gap.md`); swapchain min image
  count per present mode is untested on MoltenVK.
- Frame pacing (`doc/plans/frame_pacing.md`,
  `doc/plans/frame_pacing_adaptive_sync.md`): 60 Hz and ProMotion re-gates;
  continuous VRR cadence; the near-T alternation limit; MoltenVK fullscreen;
  Dell `displayUpdateGranularity`; Vulkan present calibration and prewarm on
  macOS; tier W on Linux.
- CI: LeakSanitizer is not enabled.
- SPIRV-Tools is pinned at upstream `19e35eae` with SPIRV-Headers from its
  DEPS, ahead of the `known_good.json` of the `tksuoran/glslang` commit
  (`CMakeLists.txt`); built and tested on macOS only. Check the Windows,
  Linux and Android CI builds, and move back to glslang's pair once glslang
  includes the fix.
- Window transparency: ImGui draws the viewport image with straight-alpha
  blending over premultiplied content, so partly transparent viewport pixels
  (a Clear Color alpha between 0 and 1, anti-aliased edges against it) come
  out darker than intended; the sky colors' alpha channel carries the falloff
  powers, so the sky itself cannot be transparent
  (`doc/erhe/window.md` "Window transparency").
- NVIDIA OpenGL: `#pragma optionNV(unroll none)` disables loop unrolling in
  every shader (`doc/erhe/shader_workarounds.md`); its frame-time cost is
  unmeasured.

## Rendering features

- Shadow lines at triangle creases under the default `receiver_plane`
  bias with `pcf_4x4` and `cull_back`: 1 px dark lines on the edges
  between lit triangles that meet at an angle (a noise terrain's 1 m
  triangles near the camera, the facet edges of a low-poly torus). They
  are in the shadow visibility term, fade with `shadow_bias`
  `normal_offset` and vanish with `shadow_cull_mode` `cull_front`. The
  receiver plane extrapolated across an edge is compared against the
  neighbour triangle's depth; the mode needs a crease term
  (`doc/erhe/shadows.md`, the receiver plane taps). Solved on terrain
  (`doc/plans/terrain.md` G10, user, 2026-11-29) by a preset
  combination (user, 2026-11-29):
  `shadow_bias` `normal_offset` in place of slope scaled "hides most
  issues", and with it a shadow depth bias constant of 1 and slope of -1
  "removes remaining aliasing". The crease term stays open for the
  default mode.
- Radiance cascades remaining work and the change-driven refit for both
  probe producers (`doc/plans/radiance_cascades.md` "Remaining work",
  `doc/plans/ddgi.md`).
- Shadow robustness review issues 2 and 4 - 11
  (`doc/reference/shadow_robustness_review_2026_09_29.md`); Metal runs and G7
  profiling (`doc/plans/shadow_robustness.md`).
- Debug line anti-aliasing: joined polylines, content wide lines, a Metal run
  (`doc/plans/debug_renderer_anti_aliasing.md`).

## Foliage scale

Costs that grow with the number of foliage items or mesh nodes, measured in
the scale step of the foliage paint tool (`doc/editor/level_tools.md`
"Foliage paint", Scale; working size 1,000 items,
`doc/plans/foliage_paint_tool.md` F12). Headless editor, one support
carrying 1,000 items.

- The carry of a surface attachment is one surface search per item:
  `Level_kits::compute_surface_carry()`
  (`level_kits_surface_attachment.cpp`, from
  `build_surface_carry_follow_ups()`) costs 17 ms per item in Debug and
  0.22 ms in Release, linear in the carried count: a shape change of a
  support with 1,000 items takes 17.6 s in Debug, 0.25 s in Release, and
  runs at every step of a live parameter drag. The remedy is a carry by
  proportional place without a search
  (`doc/plans/foliage_paint_tool_design.md` FD0.9).
- `Level_kits::build_auto_connections()` (`level_kits.cpp`) calls
  `get_local_connectors()` on every kit piece of the scene on every follow
  operation, about 35 us per piece in Debug: most of the time of moving
  one unrelated piece (7 ms at 1,200 items and 17 ms at 5,000 in Release).
  It should read only the pieces near the changed ones.
- `gather_attachments()` (`level_kits_attachment.cpp`) runs three times
  per follow operation, each a scan of the scene with a hash map of its
  own; one gather per follow operation serves all three.
- A saved scene carries each item's mesh, about 26 KB per item (36.6 MB
  at 1,200 items, 109 MB at 5,000), and the open uploads all of it before
  the kit refresh points the items at the shared kit brushes. Kit pieces
  need a saved form that names the kit brush and carries no mesh.
- Scene open: after the rendergraph prepare one frame takes 0.49 s at
  1,200 mesh nodes and 4.9 s at 5,000 (Release), growing faster than the
  node count (likely the raytrace scene preparation); open until idle is
  2.4 s and 13.5 s. In Debug the open of 1,400 items takes 74 s.
- Kit brushes are held only weakly, so every stroke and every scene open
  makes the brushes of its palette's variants again: about 1 s in Debug
  and 80 ms in Release on the first stamp of each stroke. The tool's
  palette can hold its brushes while the tool is active.
- A reopened scene runs about 1.5 ms per frame slower than the same scene
  before its save (the cause is not known).
- Items painted in one MCP call stay out of the raytrace scene's BVH for
  30 commits, so the rays of that call's later stamps test them linearly;
  interactive painting commits once a frame and is not affected.
- `erhe.raytrace.geometry` logs one info line per mesh at load ("BVH
  build ... in 0 ms"): one line per foliage item.

## Verify scripts

- `editor --headless` (`doc/agents/editor_runs.md` "Headless runs") is built
  and tested on Linux Vulkan only (2026-12-12). Build the Metal, Metal 4 and
  Windows trees and run `ctest -L "gpu|editor"` there; the configure wrappers
  of the separate headless trees are gone, so a machine's old
  `*_headless` trees can be deleted.
- Loading the prepared asset of a 14 graph scene logs "property
  'motion_mode': object is sealed" (2026-12-12, `erhe.property.log`, both
  starts). Not looked at: which load step writes a physics property of a
  locked object, and whether the value is lost.
- `scripts/texture_graph_node_verify.py` check 5: the references in
  `scripts/texture_graph_reference/` were recorded on Metal with `precise`
  hashes; the hashes are now Material Maker's text (`doc/erhe/texgen.md`),
  so seeded nodes may differ from them on other drivers. The user handles
  the Metal and cross-driver references separately (2026-12-11); not
  re-recorded yet. On Linux the whole sweep fails 283 of 1473 checks
  (2026-12-14), 254 of them check 5.
- `scripts/texture_graph_node_verify.py` non-finite results: since
  `count_nonfinite` tests the float values on the CPU, NVIDIA reports cases
  its shader compiler hid before. Not finite at a parameter's end and in no
  exception list: `bezier_curve` and `polycurve` width, `scale` scale_x and
  scale_y (NVIDIA and Intel), `crop` y1 and y2 (NVIDIA). One to some texels,
  by driver: `gaussian_blur_x_hq` and `_y_hq` size, `dilate_dilate_pass_1`
  and `fill2_dilate_pass_1` d. Compare each with Material Maker's code, then
  fix the port or list it. `NONFINITE_OK` is two-sided, and these entries are
  finite here: `voronoi_triangle` randomness (both), `tones` in_mid and
  in_max, `fill_to_uv2` (NVIDIA); decide whether an entry may name its
  drivers.
- `erhe::scene::Physics_node_geometry::node` and the node-keyed path of
  `parsers/physics_import.cpp` are never filled since the fastgltf 1.0
  port (its collider geometry has no node): remove them or keep them for
  a later format.
- With nothing explicitly active and several scenes open, the hovered
  view's scene becomes the active scene without an
  `Active_scene_changed_message` (`Selection::get_active_scene_root()`,
  `doc/editor/selection.md` "The active scene"); no defect is known from
  it.
- `scripts/terrain_verify.py` resample group: the 17 region Big Terrain's
  `terrain_create` takes about 7 s in one MCP call against the client's
  10 s timeout; with another editor run beside it the whole run stops
  with TimeoutError (2026-11-30). Run it alone.
- `scripts/terrain_verify.py` on a Debug editor on macOS: `terrain_create`
  of the navigation and walkability tool groups takes longer than the
  client's 10 s request timeout (2026-11-30). The groups pass with a longer
  timeout; the script needs one of its own for that call.
- `scripts/texture_graph_smoke_test.py` `settle()` waits a fixed number of
  frames before most exports. An export already waits for the programs and
  renders it samples, so the calls can go; run the whole script after
  removing them.
- `scripts/viewport_input_focus_verify.py` needs `--launch`: without it
  the script attaches to whatever editor holds port 3743.
- `Mcp_test.property_row_is_addressable_by_its_label` fails in the
  Windows headless Debug `ctest -L editor` when the working tree has the
  user's own edits of `config/editor/desktop_windows.json` /
  `editor_settings.json`, and passes with the committed config.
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
- `scripts/scene_roundtrip_verify.py` on Windows passes its checks and
  then exits 1: its cleanup unlinks the `phase6_*.erhe_editor` files under
  `res/editor/scenes/` while the running editor still holds the stores
  open after `close_scene`, which Windows refuses (WinError 32). The files
  stay behind (gitignored).
- `scripts/shader_fp16_verify.py` station `grazing` times out in the
  Windows headless Debug editor: `create_shape` of the 192 x 96 uv sphere
  takes about 10.6 s against the 10 s MCP client timeout. The other four
  stations pass.
- `Mcp_test.get_async_status_reports_background_work` times out (60 s) on
  the first `ctest -L editor` run after a shader source change in Debug:
  the shader module stats are recomputed on the cold SPIR-V cache and
  keep `background_idle` false. The second run passes.
- `scripts/terrain_verify.py --only-uv`: the check "a cancelled job ...
  background_idle" failed once on 2026-11-29 and passed on every rerun; a
  timing dependence in the cancel path of the texture coordinate job or in
  the check, not looked into.
- `scripts/mesh_modeling_verify.py` has no section selection, so its
  component box and paint select checks run only with the whole script.
- `scripts/undo_reference_clearing_smoke_test.py` fails 1 of 58 on the
  headless editor: "tool references: brdf_slice armed". The BRDF slice gets
  its material only while the Properties window draws the selected material
  with its "BRDF Slice" tree node expanded (`Brdf_slice::show_brdf_slice()`,
  called from `properties.cpp`), and the script selects the material without
  expanding that node. The script also has no port or editor option: it
  needs a wrapper that starts the editor and sets its `PORT`.
- `ctest -L editor`: `Mcp_test.undo_of_gltf_import_clears_the_animation_target`
  failed once of two runs on Linux headless (2026-11-20); not looked into.
- `ERHE_DEFAULT_LAYOUT=1` covers the dock layout only: window visibility
  comes from the tracked `config/editor/desktop_windows.json` (and settings
  from `editor_settings.json`), so a windowed session's edits to them change
  scripted runs. With `"operations": false` twelve Brush tool hover / click
  placement checks of `level_tools_verify.py --only-brush-normal` fail (11
  of 51 on a Linux Release tree), with `"asset_browser": false` one Create >
  Level Kit node-row click of `--only-create-menu`. A file that hides
  `Viewport_window 1` and shows `Viewport_window 2` fails eight
  `ctest -L editor` cases on both macOS headless trees (2026-12-01:
  `injected_pointer_click_selects_the_mesh_under_it`,
  `mouse_wheel_over_a_viewport_zooms_the_camera`,
  `mouse_drag_on_a_transform_handle_moves_the_selection`,
  `imgui_click_focuses_a_text_field_that_type_text_edits`,
  `imgui_hover_and_scroll_act_on_the_resolved_target`,
  `imgui_scroll_to_item_brings_a_clipped_item_into_view`,
  `capture_screenshot_annotates_imgui_items`,
  `property_row_is_addressable_by_its_label`), which pass with the
  committed file. A test launcher could take the window set from the run,
  as `ERHE_DEFAULT_LAYOUT` does the dock layout; until then
  `level_tools_verify.py --cwd <dir>` runs against a copy of the committed
  config. To look at: why a hidden Operations window changes viewport hover
  and clicks.
- `Mcp_test.mouse_drag_on_a_transform_handle_moves_the_selection` fails
  with the committed config on the macOS windowed Debug tree
  `build_xcode_metal` (2026-12-05: `moved_x` 0.036, the threshold 0.05,
  mcp_server_tests.cpp:5533), at e69b16cd5 as at head. To look at: whether
  the drag or the threshold is off on that tree.
- Deterministic clock and no time-based sleeps (AGENTS.md "Waiting for the
  editor: no time-based sleeps"; `doc/testing.md` "Verify scripts"). The
  scripts that launch the editor through `prepared_asset_verify.Editor` and
  `mcp_server_tests` follow the rule. These launch the editor themselves
  without `ERHE_DETERMINISTIC_CLOCK=1` and still sleep on editor waits:
  `pvs_verify.py`, `shadow_map_cache_check.py`, `creations/common.py`,
  `shadow_verify.py`, `gi_verify.py`, `visible_entries_check.py`,
  `shader_fp16_verify.py`, `shadow_fit_ab.py`, `mesh_modeling_verify.py`,
  `mesh_ab_capture.py`, `lod_dolly_verify.py`, `lod_roundtrip_verify.py`,
  `physics_node_pose_gate.py`,
  `geometry_spreadsheet_verify.py`, `attr_encoding_ab.py`,
  `brush_geometry_queue_soak.py`, `usd_wg_asset_survey.py`. Scripts that
  drive an editor someone else started also sleep on editor waits:
  `scene_roundtrip_verify.py`, `geometry_nodes_smoke_test.py`,
  `test_editor_mcp.py`, `overdraw_verify.py`,
  `rc_texel_verify.py`, `occlusion_wall_check.py`,
  `geometry_graph_zoom_harness.py`, `physics_drag_joint_sweep.py`,
  `content_draws_verify.py`,
  `reloadable_asset_loads_smoke_test.py`, `undo_reference_clearing_smoke_test.py`,
  the `mcp_ragdoll_*.py` scripts and the creations. Wall-time measurements
  (`bistro_frame_bench.py`, `render_thread_bench.py`,
  `tracy_startup_profile.py`, `scene_load_profile.py`,
  `frame_pacing_live_gate.py`, `vk_alloc_census.py`, `idle_memory_check.py`)
  and device scripts (`quest_bench.py`, `soak_quest.py`,
  `device_loss_repro.py`) keep the wall clock; their editor waits still
  follow the rule.

- Optimized editor for verify script runs (user, 2026-11-17: future work,
  because of the build time). A RelWithDebInfo headless editor runs the full
  `level_tools_verify.py` in about 220 s against 290 s in Debug and
  `curve_verify.py` in about 27 s against 65 s, with the same results;
  building it from scratch takes about 5 minutes. `ERHE_VERIFY` /
  `ERHE_FATAL` stay active; `assert()` and the libraries' debug checks do
  not.

## Editor features

- Texture graph, for the user to review (`doc/editor/texture_graph.md`):
  closing a group asset open in the window (Close, Scene Graph, a new
  target) drops its unsaved edits without asking; an iteration zone in
  16-bit float drifts on Metal, whose float16 writes round toward zero (50
  iterations of +0.1 give 4.96; 32-bit float is exact); the image node
  samples an sRGB texture decoded to linear, as a material slot reads it,
  where Material Maker reads the stored values; an image node whose texture
  comes back to the content library while the node is not drawn stays
  unresolved until it is drawn or edited (the library announces no
  additions); a new buffer defaults to mipmap off where Material Maker
  defaults it on; the buffer node's own preview uses linear filtering,
  which a device without 32-bit float filtering does not allow.

- Kit items, further targets and sources (`doc/editor/level_tools.md`
  "Dragging a kit item"): the foliage tool palette accepts a dragged kit item
  (user, 2026-11-22: "later also to foliage tool palette"); a kit slot dragged
  from the Inventory window into a viewport places its piece; the hotbar
  overlay itself accepts drops; the XR radial menu shows a kit slot's
  thumbnail. For the user to review: a drop places one piece and leaves the
  tool as it was, a non-chosen row carries the shape's defaults, a kit slot's
  values are used as stored (not resolved against the scene's lengths again),
  and a kit slot in the Inventory grid activates on a click.
- Geometry graph memory (user, 2026-12-12: "similar feature is needed for
  Geometry graph as well - release intermediate resources when editor is not
  open and final bake is ready"): every node of every `Graph_mesh` keeps its
  preview texture, its preview primitive and its input and output payloads
  (`geometry_graph_node.hpp`), and
  `Geometry_graph_window::update_node_previews()` renders previews for the
  graphs of every scene, shown or not. Wanted: only a graph shown in the
  editor holds them; the others hold the final output mesh once it is ready.
  The residency and release rules are those of
  `doc/editor/graph_texture.md` "Residency", and the results go into the
  caches of `doc/plans/texture_graph_memory.md` ("Later"). Needs a plan: the evaluation runs on
  shadow clones in the background, and released payloads make the next edit
  evaluate the whole graph again.
- Property rows: migrate the remaining hand-written `Property_editor` rows
  (each named by a `Property_row_id` enumerator) into registered properties,
  so every row is identified by its property; then remove `Property_row_id`
  (`doc/editor/properties_window.md` "Row ids").
- Asset fetch: show each source's license beside its Fetch button (the
  Khronos Sponza's Cryengine Limited License Agreement, the Intel scenes'
  CC BY 4.0; `doc/editor/asset_fetch.md`).
- Window defaults: the PVS, LOD and Light Mixer windows are hidden by
  default (user, 2026-11-15; `Imgui_window::set_default_visibility`). Today
  they are visible by default and open floating over the viewport when
  `desktop_windows.json` has no entry for them.
