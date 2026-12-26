# Open items: Performance and memory

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `memory-bank/topics/performance.md`,
`doc/editor/render_thread.md`; per-machine baselines: `memory-bank/local/`.

## An agent can close

- **53.** Shader variant fast start (generic shaders at startup, specialized
  variants built in the background): `doc/plans/shader_variant_fast_start_implementation.md`,
  steps in order; step 4 (the R30 target ruling) does not hold the others back.
- Threaded rendering against its design: capture the benchmark scenes with
  Tracy and compare what each phase does (thread, overlap, where the waits
  sit) with `doc/editor/render_thread.md` sections 2.1 - 2.7, 3.3 and 3.4;
  report and propose improvements before building them
  (`scripts/render_thread_bench.py --tracy`, `scripts/tracy_zone_summary.py`).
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
- Robust BVH traversal of the bvh backend's BLAS: cost unmeasured.
- Bistro GPU, found and not fixed: alpha-tested casters cast no shadows
  (`shadow_renderer.cpp` opaque primitives only); Bistro image run-to-run
  nondeterminism; the selection stencil mask writes depth-only full quads for
  alpha-tested meshes; windowed viewport is 27 % slower than headless at the
  same size; windowed tier-M deadline offset estimate (11.7 - 12.7 ms) against
  calibration (9.62 ms).

## Needs another platform or hardware

- Shader variant fast start on Metal 4 (task 53): steps 22 - 24 of
  `doc/plans/shader_variant_fast_start_implementation.md`, in a macOS session.
- Render thread: the CPU-bound measurement on a lower-floor GPU (user; NVIDIA
  driver hang risk); the frame-pipelining gain is untested on the iGPU.
- NVIDIA OpenGL: `#pragma optionNV(unroll none)` disables loop unrolling in
  every shader (`doc/erhe/shader_workarounds.md`); its frame-time cost is
  unmeasured.

## Needs the user

- Shader variant fast start (task 53): the R30 cold start target after the
  step 3 baseline, the windowed test ("User test") and the review of the
  design's D0 (`doc/plans/shader_variant_fast_start_implementation.md`).
- Render thread step 6: headset overlap verification and the windowed pacer
  check; then the user decides on merging (`doc/editor/render_thread.md`).
  `xrEndFrame` queue access stays outside the device queue mutex until then;
  headset hover entries are still read in the render phase.
- **13.** Bistro load decisions (step 5 KTX2, step 7c lazy attribute stores,
  geogram colocate serialization, worker release reopen cost):
  `doc/plans/bistro_load_profiling.md` "Status".
- Bistro load decisions (`doc/plans/bistro_load_profiling.md` Status): KTX2
  transcode (step 5), lazy attribute stores (step 7c; about 1.3 GB of empty
  stores, blocked by store sharing between `Mesh_attributes`), geogram
  colocate serialization, reopen during payload release contending on the
  heap; import completion follow-up.
- Animated materials (read, not measured): a write of one material value per
  frame rewrites every record of both material sets and repopulates the texture
  heap (`Material_set::update()`), makes `Ray_trace_scene::update_materials()`
  walk every instance, and renders each visible thumbnail of the material
  again. Measure on a scene with many materials before changing any of it.
