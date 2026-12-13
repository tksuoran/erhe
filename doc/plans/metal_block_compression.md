# Block compression on native Metal

Status: proposed

Compressed texture graph bakes, and the other users of
`erhe::graphics::Block_compressor`, on the Metal and Metal 4 backends. Extends
`doc/erhe/graphics.md` ("GPU block compressor", "Image reduction") and
`doc/editor/graph_texture.md` ("Compressed bakes", "Bake format"); follows
`doc/plans/mango_texture_compression.md`, whose decisions D1 - D5 stand.

The user, 2026-12-13: "We need to support native metal as well - ask Fable to
plan how do we get there. It is ok to use slower compressor paths initially."

Milestone 1 (steps 1 - 5): every bake format of the slot policy is encoded on
Metal and Metal 4 by CPU encoders, off the main thread, and the compression
sections of `scripts/texture_graph_smoke_test.py` pass there. Phase 2 ("Fast
path") gives `Block_compressor` a GPU implementation on Metal and is decided
from the measurements of step 1.

## State of the source

Read from the source on 2026-12-13; nothing was built or run for this plan.

- `Block_compressor` has one implementation, `vulkan/vulkan_block_compressor.cpp`
  over `mango::vulkan::TextureCompressor`. Every other backend gets the stub in
  `block_compressor.cpp`: `is_available()` false, `compress()` returns
  `unavailable`.
- The only callers of `compress()` are `reduce_rgba8_image()`
  (`image_encoder.cpp`) and `test_block_compressor.cpp`. Every editor user
  reaches it through `encode_bake()` -> `reduce_rgba8_image()`, which already
  chooses per chain: the GPU where `can_encode()` says so, else the CPU, and
  the CPU for the rest of a chain whose GPU encode failed.
- CPU encoders in `reduce_rgba8_image()`: BC7 (`bc7e_scalar`, ultrafast) and
  ASTC 4x4 (astc-encoder 5.3.0, fastest). BC5 and BC4 return false with "has
  no CPU encoder".
- Three gates stop a Metal bake before it reaches the encoder:
  `Texture_graph_baker::compress_bakes()` returns on `!is_available()`;
  `can_encode_bake()` answers true for ASTC and asks the GPU compressor for
  BC7, BC5 and BC4 (although BC7 has a CPU encoder); the `graph_textures`
  `prepare` export fails on `can_encode_bake()`.
- The glTF load-time reduction (`load_memory_budget.cpp`,
  `gltf_fastgltf.cpp`) asks for BC7 or ASTC only and encodes on the CPU on
  Metal today, on the decode workers. It needs no change in milestone 1.
- Threads of the bake encodes: the store task (`Graph_bake_store::run_store_task()`)
  runs on the background executor; Export encodes inside
  `run_parallel(executor, ...)`; `Bake_compressor::compress()` encodes on the
  main thread, from `Texture_graph_baker::update_format()` and from the
  compress command.
- Readback and upload: `Texture_renderer::read_level_0()` uses
  `Blit_command_encoder::copy_from_texture()` into a host buffer and
  `Device::submit_command_buffer_and_wait()`; `make_texture()` uploads the
  chain with `copy_from_buffer()`. Metal and Metal 4 implement all three, and
  their blit encoders derive the pitches of a block-compressed copy
  (`get_texel_pitch()`). The first run of step 2 is the first time these
  carry a compressed bake on Metal.

## Encoders in the dependencies

From `.cpm_cache/` at the pinned revisions.

| Dependency | BC4 / BC5 | BC7 | ASTC 4x4 | Notes |
|---|---|---|---|---|
| basis_universal (fork, `3cab8c5`) | `encoder/basisu_bc15_spmd.cpp`: `basisu::bc_spmd::encode_bc4()`, `encode_bc5()`; scalar on ARM, an SSE4.1 kernel behind `BASISU_SUPPORT_SSE` | `basisu_bc7e_scalar.cpp` (in use), presets ultrafast to slowest | UASTC and ASTC LDR encoders, part of the full encoder | `basisu_bc15_spmd.cpp` is compiled only under `ERHE_BASIS_ENCODER` (off on Android); its object file has no undefined symbol outside the C and C++ runtime (`nm -u` on the Debug and Release objects of a Metal tree), so it links alone like `bc7e_scalar` |
| astc-encoder 5.3.0 | - | - | `astcenc_compress_image()` (in use), presets fastest to exhaustive, its own multi-thread interface | ASTC only |
| mango-image (fork, `de944e4a`) | `source/external/bc/BC4BC5.cpp` (DirectXTex) | `BC6HBC7.cpp` (DirectXTex) | astc-encoder, off (`LIBRARY_ASTC OFF`) | `TextureCompression::compress()` spreads block rows over mango's own thread pool; linked today only by `erhe_graphics_gpu_tests`, for decoding |
| mango-vulkan-codec | GPU | GPU, mode 6 only (bc7enc's fit) | GPU, `Fast` and `High` | GLSL 450 compute sources as raw string literals in anonymous namespaces of `source/mango/vulkan/compress/*_compute.cpp`, compiled at first use by `mango::vulkan::Compiler` (glslang, Vulkan 1.2, SPIR-V 1.5) |

The BC4 encoder of basis_universal writes eight-value blocks only (a solid
block included), fits the bounding box and, with `high_quality`, refits the
endpoints by least squares; BC5 is two of them.

## Decisions

### M1. The callers' chooser stays; `Block_compressor` stays the GPU compressor

`reduce_rgba8_image()` is the one place that picks an encoder, and it gains
the two missing CPU encoders. `Block_compressor` keeps its meaning:
`is_available()` is "this backend has a GPU block encoder", `can_encode()` is
"the GPU encoder writes this format", `Block_compression_status::unavailable`
is "no GPU block encoder". They stay false / `unavailable` on Metal until
phase 2 adds a Metal implementation behind the same class, with no caller
changed. "GPU" in names, comments and log texts stays true as written.

What changes is that no caller treats a missing GPU encoder as "cannot
compress": `can_encode_bake()` answers for the format alone, and the texts
"needs the GPU block compressor" go, since every format of the slot policy
has a CPU encoder.

Evidence for this side: the chooser, its mid-chain fallback and the null
compressor of the glTF path exist; a CPU implementation behind
`Block_compressor` would call the same level encoders `reduce_rgba8_image()`
owns, refuse texture sources, and make `is_available()` true on backends
where the only thing "available" is the fallback every caller already has.

OpenGL takes the same path: bakes compress there with the CPU encoders where
the device samples a family. `none` reports no format as filterable
(`null_device.cpp`), so `get_block_family()` is empty and the bakes stay
uncompressed with the existing "samples neither" report.

### M2. Apple GPUs keep the family `get_block_family()` gives: BC where sampled

The Metal backends answer `get_format_properties()` from Apple's feature set
table (`metal_pixel_format_table.cpp`), in the column of the family
`metal_resolve_gpu_family()` picks, Apple families before Mac2:

- BC rows are filterable in the Apple9, Apple10 and Mac2 columns only. The
  M4 Pro resolves to Apple9, so it gets BC, as it does on Vulkan.
- Apple2 - Apple8 report BC as not filterable and get ASTC 4x4: the iPhone
  and iPad GPUs before Apple9, and by this table also an Apple silicon Mac
  whose highest family is Apple7 or Apple8, whatever
  `MTLDevice::supportsBCTextureCompression()` says there ("Later").
- The ASTC rows are absent from the table, so the backend's fallback reports
  ASTC as filterable on every Metal device.

BC is the better family for a CPU path. Three of the five slots (normal,
metallic-roughness, occlusion) are BC5 or BC4, whose encoder is an integer
bounding box fit per channel; only base color and emissive need the slow BC7
encoder. With ASTC all five slots go through astc-encoder, and its fastest
preset writes no dual plane blocks for the two channel slots:
`doc/plans/mango_texture_compression.md` "Measurements" has the CPU encoder
at 59.66 dB (medium) against 68.55 dB for the GPU `High` encoder on the two
channel normal map, where BC5 holds each channel in its own 8 bit endpoints.

### M3. CPU encodes of a bake run on the background executor

Cost estimate, not a measurement (step 1 measures). A full chain is 4 / 3 of
level 0: 1.40 megapixels (87 381 blocks) at 1024, 5.59 megapixels (349 525
blocks) at 2048. The Sponza run of `doc/plans/mango_texture_compression.md`
gives the one measured figure: 72 chains of 4096 x 4096 to BC7 take 404.7 s
longer with the CPU encoder than with the GPU one, in a Debug build, on the
glTF decode workers - 0.25 s of wall time per megapixel across W workers.

| BC7 chain, Debug | W = 1 (lower bound) | W = 10 |
|---|---|---|
| 1024 | 0.35 s | 3.5 s |
| 2048 | 1.4 s | 14 s |

A Release build is several times faster; BC5 and BC4 are a small fraction of
BC7; ASTC fastest is of BC7's order. Even the lower bound is twenty frames,
so the decision holds whatever step 1 measures: a bake's CPU encode never
runs on the main thread while the editor draws.

- The store task and Export already encode on workers.
- `Bake_compressor::compress()` hands each encode to the background executor
  as a job that owns its layout pixels, and the finished blocks are installed
  on the main thread by the path that installs stored blocks (step 3).
- The compress command (`compress_graph_texture`, the menu entry) runs the
  same jobs and waits for them before it returns: its reply lists what was
  compressed, and the smoke test reads it. Its wait is the longest slot, not
  the sum.
- One path on every backend. `compress()` of the Vulkan compressor is already
  called from workers (store task, glTF decode workers; calls are serialized,
  submits take the queue mutex), and an inline path beside the jobs would
  have to predict which encoder `reduce_rgba8_image()` picks - it sends ASTC
  sources with alpha below one to the CPU on Vulkan too.

### M4. A key names the encoder input, never the encoder

Blocks of a CPU encoder and of a GPU encoder share the store key and the
Texture item key of the same bake. This is the rule in force:
`doc/editor/prepared_assets.md` ("The key names no encoder: the GPU
compressor and the CPU astc-encoder write interchangeable items") and
`doc/erhe/graphics.md` "Image reduction" (a cached reduction is valid
whichever encoder made it); on Vulkan one key already covers a GPU-made and a
CPU-made ASTC item, by the source's alpha. Format, size, level count and
layout are equal, so an editor asset or prepared scene made on one backend
loads on another without encoding again.

`c_bake_encode_recipe_version` and the key fields are unchanged by this plan:
step 1 adds encoders for formats that had none on the CPU and changes no byte
of an item that exists. Both encoders are held to the same PSNR floors by the
tests of step 1. What the rule gives up is stated as open decision O2.

## Steps

Each step is one commit, checked with its own command alone (`AGENTS.md`
"When to run the slow test suites"). Editor runs and GPU tests use the Debug
trees `build_xcode_metal` and `build_xcode_metal4`; the scripts launch their
editors with `--headless`.

1. `erhe::graphics`: BC5 and BC4 on the CPU.
   `src/erhe/graphics/CMakeLists.txt`: `encoder/basisu_bc15_spmd.cpp` moves
   from the `ERHE_BASIS_ENCODER` list to `_basisu_standalone_sources`, with
   `BASISU_SUPPORT_SSE=0` on it. `image_encoder.cpp`: a level encoder that
   gathers each 4 x 4 block with the edge clamp `encode_bc7_level()` uses and
   calls `basisu::bc_spmd::encode_bc5()` / `encode_bc4()` (scalar,
   `high_quality` true), after `bc_spmd::init()` once; the "has no CPU
   encoder" branch goes; the `Block_encode_format` comments read "R and G"
   and "R". `CHANGELOG.md`.
   Tests, `test_image_encoder.cpp`: a BC5 and a BC4 chain have
   `get_reduced_byte_count()` bytes and the full level count; level 0 of the
   normal image of `test_block_compressor.cpp` decodes (in the test: two
   endpoints, eight values) within 41 dB over R and G, the floor of
   `Block_compressor_test.bc5_normal`; constant 0 and constant 255 decode
   exactly. `test_block_compressor.cpp`:
   `reduction_encodes_levels_on_the_cpu` reduces with a null compressor to
   BC7, BC5, BC4 and ASTC 4x4 and holds the floors of the GPU cases through
   `expect_psnr_floor()`, which decodes on the GPU where the device samples
   the format. `Image_encoder.DISABLED_encode_timing` logs the wall time of
   one chain per format at 1024 and 2048.
   Checks: `erhe_graphics_tests --gtest_filter=Image_encoder.*`;
   `erhe_graphics_gpu_tests --gtest_filter=Block_compressor_test.*` in
   `build_xcode_metal` and `build_xcode_metal4`; the timing case with
   `--gtest_also_run_disabled_tests` in Debug and Release, its figures
   written into "Measurements".
2. Editor: the gates. `can_encode_bake(format)` is true for every format
   `get_block_encode_format()` names and takes no compressor;
   `encode_bake()` loses its "needs the GPU block compressor" text;
   `Texture_graph_baker::compress_bakes()` loses the `is_available()` return
   and `Bake_compressor` holds a `Block_compressor*`; the export gate and its
   text in `scene_export.cpp` go; `Graph_bake_store::can_encode()`,
   `start_task()` and `collect_graph_bake_item_keys()` follow the signature.
   The encode still runs where it runs today.
   Smoke test: the docstring names the backends; no expectation changes (the
   sections take the family from the editor's reply).
   Check, on each of the two trees:
   `scripts/texture_graph_smoke_test.py --editor <tree>/bin/Debug/editor --only stored_bakes,bake_format,compression`.
   A failure of readback or of the compressed upload on Metal is fixed in
   the backend in this step, and reported.
3. Editor: encode jobs (decision M3). `Bake_compressor::compress()` without
   stored blocks reads the bake back, makes the layout pixels and records the
   refusal as now, then queues a job; the job runs `encode_bake()` on
   `App_context::background_executor` and owns everything it reads. A
   finished job requests one format update of its graph on the main thread;
   that update's `compress()` takes the job's blocks through the
   `Stored_blocks_lookup` seam and installs them when the node's bake serial
   is still the job's, else drops them. The command waits for the jobs it
   queued. `get_async_status` counts graphs with jobs in flight, and the
   baker waits for its jobs before it is destroyed.
   Smoke test, `section_compression`: after a compressing format update the
   scene reaches the compressed formats by the existing `wait_formats()`
   loops; one added check reads `get_async_status` while a 1024 bake
   compresses and again when idle.
   Check: the step 2 command on both trees.
4. Documents. `doc/erhe/graphics.md`: "GPU block compressor" (which backends
   have one), "Image reduction" (the four CPU encoders, their presets, where
   BC5 and BC4 come from). `doc/editor/graph_texture.md` "Compressed bakes"
   and "Bake format": the jobs, the command's wait, the line "Off Vulkan the
   compressor is unavailable" replaced by what runs there.
   `doc/plans/mango_texture_compression.md` "Built": `Block_compressor`
   "(Vulkan; the CPU encoders elsewhere)". Check:
   `python3 scripts/check_doc_links.py`.
5. Final pass of milestone 1, once, by the orchestrator: the full
   `erhe_graphics_tests`; `scripts/run_graphics_tests_metal.sh` and the same
   with `METAL_BACKEND=metal4`; the full `scripts/texture_graph_smoke_test.py`
   on both Metal trees and on the Vulkan tree
   (`build_xcode_vulkan`, KosmicKrisp); `editor_asset_tests` and
   `editor_texture_graph_tests`; `build_xcode_none` builds `editor`;
   `src/example`, `src/hello_swap` and `src/hextiles` build. Then the user's
   windowed check: a 2048 material graph in a `native_compressed` scene on
   the windowed Metal editor stays interactive while its bakes compress.

On the user's other machines: the Windows OpenGL tree (bakes now compress
there), and the Android build, where `basisu_bc15_spmd.cpp` is compiled for
the first time.

## Order with the bake mip plan

`doc/plans/normalmap_mip_quality.md` steps 6 - 10 are open on this branch and
share files with every step here:

| Files | That plan | This plan |
|---|---|---|
| `image_encoder.{hpp,cpp}`, `test_image_encoder.cpp`, `CHANGELOG.md` | step 6 | step 1 |
| `bake_compression.{hpp,cpp}`, `texture_graph_baker.cpp`, `graph_bake_store.cpp`, `scene_export.cpp`, the output nodes' `compress()` | steps 7, 8 | steps 2, 3 |
| `section_compression` of the smoke test | step 8 | steps 2, 3 |
| `doc/erhe/graphics.md` "Image reduction", `doc/editor/graph_texture.md` "Compressed bakes" | step 9 | step 4 |

This plan starts when that plan's step 9 is committed. Step 7 there adds a
second source image to the three encode callers and step 8 a forced ORM
bake; the jobs of step 3 here are cut around those, so they come after. That
plan's step 10 (its final pass, on Linux Vulkan) runs before or after this
plan; its remark that the `can_encode_bake()` gate keeps failing an export
ends with step 2 here.

## Fast path (phase 2)

A GPU encoder behind `Block_compressor` on Metal and Metal 4. Its largest
user is the glTF load-time reduction (Sponza: 601.9 s on the CPU encoders
against 197.2 s), then BC7 bakes; BC5 and BC4 need none.

| Option | What it takes | Assessment |
|---|---|---|
| A. mango's kernels through erhe's shader pipeline | The kernels are GLSL 450 compute shaders: a `sampler2D` read with `texelFetch`, one `std430` output buffer, a `push_constant` block, local size 8 x 8; BC7, BC4 / BC5 and ASTC `Fast` are one dispatch each. erhe compiles GLSL compute shaders for every backend already (glslang, then SPIRV-Cross to MSL on Metal: `res/shaders/*.comp`), so SPIRV-Cross translates them as a matter of course. The interface block is rewritten to erhe's binding rules (no push constants, the Metal texture and buffer index rules of `doc/erhe/metal_backend.md`); the kernel body is kept. The implementation is a second `Block_compressor_impl` written against `erhe::graphics` (compute pipeline, buffers, a blocking submit), so one file serves Metal, Metal 4 and OpenGL | Recommended. BC7 first |
| B. A Metal codec in the mango fork | mango has no Metal layer; `TextureCompressor` and every `*_compute.cpp` are written against Vulkan handles. A Metal twin is a new backend in mango, twice (Metal 3 and the Metal 4 command model), maintained in the fork until upstream wants it | Most work, least reuse |
| C. Own compute shaders | Option A without mango's tested kernels | No reason while A is possible |

What decides: the Release figures of step 1 (if a 2048 BC7 chain on a worker
is short enough for the user, phase 2 serves only the glTF load); whether the
kernel sources reach erhe as copies under `res/shaders/` or through a header
the mango fork exports (O4; t0rakka/mango#59 on the shader licenses is open);
and quality, since mango's GPU BC7 writes mode 6 only - its PSNR against
`bc7e_scalar` is measured with the existing `Block_compressor_test` helpers
before the kernel is adopted. `ASTC High` (5642 lines, ten storage buffers)
is ported only when a Metal device of the ASTC family is a target.

Phase 2 units, briefed when it starts: 6. the BC7 kernel and the compute
implementation (`opus`: backend path, binding rules, blocking submit and the
texture source contract), `Block_compressor_test.*` running on Metal;
7. BC5 / BC4 and ASTC `Fast` kernels on the pattern of 6 (`sonnet`), only
those the measurements ask for; 8. documents and the final pass.

## Open decisions

- O1. Starting before the bake mip plan closes. Recommendation: wait for its
  step 9 ("Order with the bake mip plan"); starting earlier means rebasing
  steps 2 and 3 over its steps 7 and 8.
- O2. Shared keys (decision M4) let a lower quality CPU item stand in for a
  GPU item for as long as it is stored: ASTC from astc-encoder fastest is
  about 9 dB under the GPU `High` encoder on a two channel normal map, and a
  `quest` export made on Metal ships it. Recommendation: keep the shared
  key, and raise the CPU ASTC preset of bake encodes to medium once step 1
  has its timing (workers make the time affordable), with a bump of
  `c_bake_encode_recipe_version` in that commit. The alternative is an
  encoder class field in both keys, which makes every store encode again
  when it moves between backends.
- O3. BC7 preset of bake encodes: ultrafast today, shared with the glTF
  load. Recommendation: keep it for milestone 1; choose from the step 1
  timing and a PSNR figure whether bakes take `basic`, with the same recipe
  bump as O2.
- O4. How mango's kernel sources reach erhe (phase 2). Recommendation: ask
  upstream for a header that exports them, and until then carry copies under
  `res/shaders/` with their license headers.

## Harness

`doc/agents/orchestration_harness.md` governs roles, briefs, reports, review
and integration; this section holds only what is specific to these steps. A
unit is one step; a brief copies the step's text and names the decisions
(M1 - M4) the step refers to.

| Step | Coder | Why this model |
|---|---|---|
| 1 | `sonnet` | the source file, the functions to call, the tests and their floors are given |
| 2 | `sonnet` | a signature change and removals at named sites; a Metal backend failure is reported, then fixed on the orchestrator's word |
| 3 | `opus` | ownership and threading of the jobs, the install through the stored blocks seam, shutdown |
| 4 | `sonnet` | documents, from this plan and the coders' report lines |
| 5 | orchestrator | runs the final pass itself |

- One coder at a time, in the main clone; steps 1 - 3 depend on each other in
  order and share no lane worth a worktree.
- Scout, `sonnet`, before the step 3 brief: how a finished background task
  reaches the main thread in the editor (`Graph_bake_store::update()` polls
  `Background_task::is_done()`; whether a thread-safe main-thread queue
  exists), and what the two output nodes' `compress()` keep between calls
  after the bake mip plan's step 8. Steps 1 and 2 need no scout: "State of
  the source" and the step texts name the sites.
- Fable medium review, one for milestone 1: R1 after step 3, over the
  commits of steps 1 - 3 - the encoder's block gathering and edge blocks,
  what the removed gates still guarded, and the jobs (what a job owns, the
  serial check, the command's wait, shutdown). At R1 `build_xcode_vulkan`
  runs the step 2 command, and `build_xcode_none`, `src/example`,
  `src/hello_swap` and `src/hextiles` build. Phase 2 has R2 after its unit 6.
- Each brief states: the build tree and its editor path, `ERHE_MCP_PORT`
  when the user's editor may be running (`doc/agents/editor_runs.md`), the
  step's own check and nothing wider, and that timing figures are reported,
  never asserted.

Token use: three of the four coded units run on `sonnet` because this plan
names their sites, interfaces and tests; `opus` is spent on the one unit that
decides structure; Fable reads one group in place of three diffs; one scout
replaces the orchestrator reading the baker and the store.

## Measurements

Filled by step 1: wall time of one chain per format (BC7, BC5, BC4, ASTC 4x4)
at 1024 and 2048, Debug and Release, on one worker.

## Later

- `Device::get_format_properties()` on Metal consults
  `supportsBCTextureCompression()`, so an Apple silicon Mac of family Apple7
  or Apple8 gets BC; the ASTC rows enter the table.
- A level's block rows spread over workers (astc-encoder's own thread
  interface, independent `bc7e_scalar` rows), which shortens the compress
  command's wait.
- The open points of `doc/plans/mango_texture_compression.md` "Remaining"
  stay there.
