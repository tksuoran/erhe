# Open items: Quest

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/agents/quest.md` and the `erhe-quest-launch` skill;
performance: `doc/plans/quest_performance.md`.

Every item under "Needs another platform or hardware" needs the headset.

## An agent can close

- Android toolchain: newer NDK, Android Gradle plugin, Gradle and Vulkan validation layer (`scripts/dependency_versions.py`
  lists them), in the `android-project/` of the SDL fork (`doc/android.md` "Updating SDL"). Plugin 9 removes
  `applicationVariants`, which `app/build.gradle` uses.
- Re-pose `config/editor/benchmark_bistro.json` for the upright Bistro (the
  source rotated -90 degrees about X); the street benchmarks follow the
  scene's camera animation and need no pose of their own.

## Needs another platform or hardware

- **1.** Quest session follow-ups: "Quest session follow-ups" below
  (`doc/agents/quest.md` "Bistro scene data on the device").
- Quest: a launch with no scene aborts in `scene_view.cpp:332`.
- Quest: `render_scene_image` crashes (SIGSEGV in
  `Render_pass::start_render_pass` from `Shadow_renderer::draw` in the capture
  chain), also with a plain glb.
- `request_exit` on the Quest aborted in 3 of 6 runs (2026-12-14, after
  `load_scene` and `set_headset_scene`): `~App_message_bus` ran `~Scene_root`,
  whose buffers lock a mutex of the destroyed `Device_impl`. `~Editor` now
  drops the queued messages first; repeat the runs on the Quest. The desktop
  never showed the abort.
- An APK update (`adb install -r`) keeps the `config/` and
  `res/editor/assets/` copies the first launch migrated to the writable
  directory (`main.cpp`, `erhe::file`), so new defaults and
  `config/editor/mcp_tools.json` reach the device only through a clean
  reinstall: an updated editor logs "tool 'set_headlamp' has a handler but
  is missing" (2026-12-03). `mcp_tools.json` describes the build and is
  not user state; decide which files are migrated and when they refresh.
- The right trigger still selects while travelling.
- Storage buffers per fragment stage: the standard layout's fragment stage
  declares nine storage buffers since the SDF raymarch variant gave binding
  5 the fragment stage (`doc/erhe/shader_variants.md` "SDF raymarch"). Log
  `maxPerStageDescriptorStorageBuffers` at device init on the Quest and
  confirm it is at least nine.
- **7.** Quest 3 performance (needs the headset): `doc/plans/quest_performance.md`;
  the Bistro configuration sweep continues its "Next configurations" list.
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
- Quest: binning is unmeasured (needs metavr); the lit fps gap against
  `doc/plans/pvs.md`; heavy-scene edge line compute (about 39 ms of the GPU
  frame) and the default color pass (grid 2 ms, shadow math)
  (`doc/plans/quest_performance.md`).
- Quest VmHWM is CPU heap; the stored raytrace data (about 362 MB) is the
  next candidate (lazy raytrace).
- **8.** Quest fragment shader, the mobile shading variant (needs the headset
  for the device gates; the desktop gates run headless):
  `doc/plans/quest_fragment_shader.md` "Build order".
- **19.** Worker executors: built and measured on desktop
  (`doc/plans/worker_executors.md` "State" and "Remaining"); the Quest
  measurement waits for the headset.
  Curve hover gizmo (U62 - U65) waits for the
  user's windowed review; its last commit (the miniature scale) is not
  built.
- Headset: worn visual check of the draw-list path; headset per-eye passes
  of the shadow-texel visualization barrier path.

## Needs the user

- `origin/lod` is stale after its rebase onto `main`: force-push or delete
  (user decision).
