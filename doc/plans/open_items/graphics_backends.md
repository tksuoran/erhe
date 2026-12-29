# Open items: Graphics backends, frame pacing, libraries

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: the backend's document (`doc/erhe/vulkan_backend.md`,
`doc/plans/metal_backend.md`), `doc/erhe/gpu_coding_rules.md`; pacing:
`doc/plans/frame_pacing.md`.

## An agent can close

- Barrier leftovers: Vulkan tracked-layout VERIFY, intra-dispatch barrier
  cleanup, the Metal 4 drawable wait tail
  (`doc/plans/resource_barriers.md`).
- In-place uploads in `doc/plans/mesh_memory.md` keep their write-after-read
  gap.
- SPIRV-Tools `MergeReturnPass` aborts in a Debug editor (assertion in
  `Instruction::unique_id()` from `UserEntryLess` during a def-use update in
  `MergeReturnPass::BranchToBlock`), reached from the shader statistics job
  (`Shader_session_programs::run_stats_job()` -> `make_report_stage()` ->
  `optimize_spirv()`). Seen once, 2026-11-15; the shader is not identified.
  Same signature as KhronosGroup/SPIRV-Tools issue 6711 (open); the pin
  already holds the one merged fix (PR 6885). Next: capture the module that
  triggers it.
- Scene close under running tasks has had no thread sanitizer run: the
  sanitizer tree is not built on the Linux machine (disk), and its editor is
  windowed. The scenario is the `mcp_server_tests` case
  `scene_close_and_reset_with_mesh_operations_and_import_in_flight`.
- CI: LeakSanitizer is not enabled.
- MoltenVK is not supported (user, 2026-12-28) and the portability subset is
  gone from the code. Remove the workarounds that are left: `use_moltenvk`,
  the instance extension `VK_KHR_portability_enumeration` (first see on a Mac
  that KosmicKrisp is found without it), the forced indirect draw emulation,
  the `CONSTANT_COLOR` blend factors in `app_rendering.cpp`, the immutable
  comparison samplers and `moltenvk_display_timing`; then its mentions in the
  documents and in Work order item 6.

## Needs another platform or hardware

- **5.** Metal 4 gates at the external display, then the Metal 3 keep or remove
  decision (`doc/plans/metal_backend.md` section 7;
  `doc/plans/resource_barriers.md` for the barrier leftovers).
- Metal 4 gates at the Dell (pacing cached vs fresh, Metal 4 vs Metal 3,
  fullscreen re-gate on the Dell and ProMotion), then the Metal 3 keep or
  remove decision (`doc/plans/metal_backend.md` section 7).
- **6.** Frame pacing re-gates: fixed 60 Hz, the display's update granularity,
  MoltenVK fullscreen (`doc/plans/frame_pacing_adaptive_sync.md`
  "Verification").
- Frame pacing (`doc/plans/frame_pacing.md`,
  `doc/plans/frame_pacing_adaptive_sync.md`): 60 Hz and ProMotion re-gates;
  continuous VRR cadence; the near-T alternation limit; MoltenVK fullscreen;
  Dell `displayUpdateGranularity`; Vulkan present calibration and prewarm on
  macOS; tier W on Linux.
- **49.** Outlined, display-scaled text (`erhe::ui::Font`, `Text_renderer`): run
  `erhe_renderer_gpu_tests` on Metal 4. Linux passes on Vulkan and OpenGL
  (2026-12-14).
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
  On Windows (AMD) it fails in about 1 of 200 repeats.
- Jolt is held at v5.6.0: raise it at the first release after v5.7.0, which has the fixes
  of `JobSystemThreadPool` (Jolt issue 2231); check on a computer with fewer than 10 processors.
- `tinybvh`: `Shared_edge_ray.HitsOneOfTheTwoTriangles` of
  `erhe_raytrace_tests` fails (122 missed rays at 1.7 m, 702 at 900 m). Only the
  `bvh` backend has the edge tolerance (`doc/erhe/raytrace.md` "Shared edges").
- MoltenVK: the SPIRV-Cross inline-precise-helper fix has to reach a MoltenVK
  release (`doc/plans/apple_gpu_shader_gap.md`); swapchain min image
  count per present mode is untested on MoltenVK.
- A headless Metal Debug editor once stopped in the render thread's "tick:
  submit + end_frame" (watchdog "Main loop STALLED") during the persistence
  group of `scripts/level_tools_verify.py` (2026-11-18, step 79 work); the
  re-run passed. Not reproduced.
- macOS: with the Vulkan SDK `setup-env.sh` sourced, SDL's Cocoa surface
  creation gets MoltenVK's `vkGetInstanceProcAddr` and every GPU test and the
  editor segfault (not fixed in code). Measure the editor's SIGTERM exit on
  macOS: exit now waits only for the running shader stats jobs
  (`doc/editor/shader_analytics.md` "Session programs").
- **11.** Scene round-trip device loss (needs the NVIDIA GPU):
  `doc/plans/scene_roundtrip_failures.md`.

## Needs the user

- **39.** Power save as an input of the frame pacer: built, enforcement on; the
  user's test on the Radeon 890M machine remains, including the frames
  over 200 ms seen after focus returned (`doc/plans/power_save_pacing.md`
  "User test").
