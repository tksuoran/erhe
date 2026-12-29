# Block compression on native Metal

Status: in progress

Steps 1 - 6 are built (2026-12-13): the M4 Pro reports BC and ASTC 4x4 on both Metal
backends and on Vulkan, and the CPU encoders are timed in "Measurements".
The Fable review R2 (and R1, which it was to include) and the final pass of
step 7 were skipped on the user's word (2026-12-13): each step ran its own
checks on Metal, Metal 4 and Vulkan, the whole suites did not run on the
result. The user's windowed check of milestone 1 remains.

Phase 2 is started (the user, 2026-12-13: "Instead do the metal gpu
compression", in place of the review and the final pass). State:

- Unit 8, the fork change, is ffedfcbc on the branch `block-kernels` of
  `tksuoran/mango`, pull request tksuoran/mango#1 against the fork's `erhe`
  branch. The encode check equals the
  reference blocks (8 of 8 on KosmicKrisp) and
  `Block_compressor_test.*` passes on KosmicKrisp at the new pin. The license
  files the kernel comments name (`info/LICENSE-ASTC.md`,
  `info/LICENSE-BC7.md`) are absent from mango; the pull request says so.
- Unit 9, BC7 and the compute implementation, is built and reviewed (R3):
  `doc/erhe/graphics.md` "Compute block encoder". Its blocks have the PSNR of
  Vulkan's on KosmicKrisp to every printed digit (42.39 dB color, 40.28 dB
  detail; `bc7e_scalar` ultrafast 43.78 and 41.41). A Release chain, GPU
  against CPU: 12 / 60 ms (1024), 33 / 240 ms (2048), about 100 / 960 ms
  (4096); the first encode adds about 0.3 s for the shader.
- Unit 10, ASTC: `High` (dual plane) and `Fast` are built on Metal and
  Metal 4. mango exports the `High` kernel on the branch `astc-high-kernel`
  (60c9cedd, pull request tksuoran/mango#2 on top of #1); erhe's pin is that
  plus the chunk limit by `maxStorageBufferRange` (14878026, branch `storage-buffer-range`).
  Against KosmicKrisp, `High` blocks are identical on the 128 and 1024 test
  images and 20 of 262144 differ at 2048, with the same PSNR. A Release chain
  of the normal image, GPU against the CPU's `medium_dual_plane`: 12 / 1258 ms
  (1024), 37 / 4158 ms (2048), 127 / 11804 ms (4096). The first encode takes
  1.2 s more for the pipelines. On a noisy color image `High` is 1 dB under
  the CPU's `medium` (42.5 against 43.5 dB), on Vulkan as on Metal.
- Unit 10, BC5 and BC4, is built (`doc/erhe/graphics.md` "BC5 and BC4"): the
  blocks are identical to KosmicKrisp's and closer to the source than the CPU
  encoder's. Every bake format is encoded on the GPU on Metal, Metal 4 and
  Vulkan with equal quality; ASTC with alpha is the CPU's on all three.
- Unit 11, the final pass, is done (2026-12-13), with a review of unit 10:
  the graphics GPU tests (287 on Metal and Metal 4, 275 on KosmicKrisp), the
  full `scripts/texture_graph_smoke_test.py` (1163 of 1163 on each of the
  three), `scripts/prepared_asset_verify.py` on Metal (401 of 401),
  `editor_asset_tests`, `editor_texture_graph_tests`, and the builds of
  `build_xcode_none`, `example`, `hello_swap` and `power_deluxe`.

What remains:

- The user's windowed check (step 7) of the CPU encoder. With the GPU encoder
  the user saw no difference between uncompressed, BC7 and ASTC 4x4 base color
  (Metal, 2026-12-13); the other slots were not looked at.
- The encoder as a scene property (decision M6) is built
  (`doc/editor/graph_texture.md` "Bake format"). Not run: its Properties row in a
  window, its disabled state on OpenGL, and a prepared run with `cpu`.
- Windows: mango's new sources have not been compiled with MSVC (they compile
  with the NDK, Quest release APK, 2026-12-14).
- The pull requests tksuoran/mango#1 and #2, which the pin depends on.
- A glTF texture whose upload faults on the GPU is logged and still used
  (`Image_transfer::flush()`).
- "Experiments from bc7f", for the quality of BC7.

Compressed texture graph bakes, and the other users of
`erhe::graphics::Block_compressor`, on the Metal and Metal 4 backends. Extends
`doc/erhe/graphics.md` ("GPU block compressor", "Image reduction") and
`doc/editor/graph_texture.md` ("Compressed bakes", "Bake format"); follows
`doc/plans/mango_texture_compression.md`, whose decisions D1 - D5 stand.

The user, 2026-12-13: "We need to support native metal as well - ask Fable to
plan how do we get there. It is ok to use slower compressor paths initially."

Rulings of the user, 2026-12-13: "I want to review the native metal plan
before it is started" - no step starts before that review - and: "We want to
support also ASTC, dual plane, on Mac. I believe M4 does support ASTC. Add
Scene property which lets user to choose BC vs ASTC formats on devices that
support both." And: "The plan is otherwise ok" - decisions M1, M3 and M4
stand as rulings, as do the start order and the BC7 preset ("Rulings"). On
mango's kernel sources: "we can make PR in our mango fork and pin erhe to use
the PR. I'll prepare fork clone." (decision M5).

Milestone 1 (steps 1 - 7): the scene chooses the block family of its bakes;
every bake format of the slot policy, in both families, is encoded on Metal
and Metal 4 by CPU encoders, ASTC with dual plane blocks, off the main
thread; and the compression sections of `scripts/texture_graph_smoke_test.py`
pass there in both families. Phase 2 ("Fast path") gives `Block_compressor` a
GPU implementation on Metal and is decided from the measurements of step 2.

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
- The family: `get_block_family(device)` is called by
  `Texture_graph_baker::compress_bakes()`, by `Graph_bake_store::get_family()`
  (cached once for the store; read by `can_encode()`, `read_compressed()`,
  `add_cache_uses()` and `start_task()`) and by
  `collect_graph_bake_item_keys()`. Export takes its family from the export
  target (`scene_export.cpp`: `astc_4x4` for `quest`, BC for `pc`) and asks
  the device only whether it samples BC, for the stamps.
- Readback and upload: `Texture_renderer::read_level_0()` uses
  `Blit_command_encoder::copy_from_texture()` into a host buffer and
  `Device::submit_command_buffer_and_wait()`; `make_texture()` uploads the
  chain with `copy_from_buffer()`. Metal and Metal 4 implement all three, and
  their blit encoders derive the pitches of a block-compressed copy
  (`get_texel_pitch()`). The first run of step 2 is the first time these
  carry a compressed bake on Metal.
- The Metal answer for block formats: `get_format_properties()` reads the
  table `scripts/metal_format_tables/generate.py` writes
  (`metal_pixel_format_table.cpp`, and its Metal 4 twin), in the column of
  the family `metal_resolve_gpu_family()` picks, Apple families before Mac2.
  The BC rows are filterable in the Apple9, Apple10 and Mac2 columns. The
  generator leaves ASTC out ("not used by erhe on macOS"), so an ASTC format
  falls to the "absent from the table" branch, which reports every color
  format as filterable. `MTL::Device::supportsBCTextureCompression()`
  (metal-cpp has it) is not consulted.

## Encoders in the dependencies

From `.cpm_cache/` at the pinned revisions.

| Dependency | BC4 / BC5 | BC7 | ASTC 4x4 | Notes |
|---|---|---|---|---|
| basis_universal (fork, `3cab8c5`) | `encoder/basisu_bc15_spmd.cpp`: `basisu::bc_spmd::encode_bc4()`, `encode_bc5()`; scalar on ARM, an SSE4.1 kernel behind `BASISU_SUPPORT_SSE` | `basisu_bc7e_scalar.cpp` (in use), presets ultrafast to slowest | UASTC and ASTC LDR encoders, part of the full encoder | `basisu_bc15_spmd.cpp` is compiled only under `ERHE_BASIS_ENCODER` (off on Android); its object file has no undefined symbol outside the C and C++ runtime (`nm -u` on the Debug and Release objects of a Metal tree), so it links alone like `bc7e_scalar` |
| astc-encoder 5.3.0 | - | - | `astcenc_compress_image()` (in use), presets fastest to exhaustive, its own multi-thread interface | ASTC only; dual plane under "ASTC dual plane on the CPU" |
| mango-image (fork, `de944e4a`) | `source/external/bc/BC4BC5.cpp` (DirectXTex) | `BC6HBC7.cpp` (DirectXTex) | astc-encoder, off (`LIBRARY_ASTC OFF`) | `TextureCompression::compress()` spreads block rows over mango's own thread pool; linked today only by `erhe_graphics_gpu_tests`, for decoding |
| mango-vulkan-codec | GPU | GPU, mode 6 only (bc7enc's fit) | GPU, `Fast` and `High` | GLSL 450 compute sources as raw string literals in anonymous namespaces of `source/mango/vulkan/compress/*_compute.cpp`, compiled at first use by `mango::vulkan::Compiler` (glslang, Vulkan 1.2, SPIR-V 1.5) |

The BC4 encoder of basis_universal writes eight-value blocks only (a solid
block included), fits the bounding box and, with `high_quality`, refits the
endpoints by least squares; BC5 is two of them.

## ASTC dual plane on the CPU

From `Source/astcenc_compress_symbolic.cpp` and `astcenc_entry.cpp` of the
pinned astc-encoder. Every preset can write dual plane blocks; two early
outs decide whether a block gets there:

1. The single plane search comes first and ends the block when its error is
   under the quality target `tune_db_limit` ("quality hit"). For 4 x 4 LDR
   blocks the target is 43.1 dB (fastest and fast), 52.9 dB (medium), 62.9 dB
   (thorough) and 158 dB (very thorough, exhaustive).
2. Then the dual plane modes are tried, one per component, unless the lowest
   correlation between two channels of the block is above
   `tune_2plane_early_out_limit_correlation`: 0.85 (fastest), 0.90, 0.95
   (medium), 0.97, 0.98, 0.99 (exhaustive). A constant channel counts as
   correlation 1 and its own plane is skipped.

erhe's two channel layout (X or metallic in R, Y or roughness in G, B zero,
alpha 255) with the identity swizzle it passes therefore leaves the R - G
correlation as the only one in play and G and R as the plane candidates: the
layout allows dual plane. What stops it today is early out 1: the measured
CPU encode of `doc/plans/mango_texture_compression.md` (medium, 59.66 dB, no
dual plane block) passes medium's 52.9 dB target in a single plane and never
looks further. `ASTCENC_FLG_MAP_NORMAL` is not the answer: it sets the
weights for the L + A layout (X in RGB, Y in alpha), which is not the
layout the shader reads.

The CPU encoder therefore takes one of three configs, `Cpu_astc_effort`:

- `fast`: the fastest preset, unchanged, for the glTF load-time reduction.
- `medium`: the plain medium preset, for the bakes of base color, emissive
  and occlusion.
- `medium_dual_plane`: preset medium, then `tune_db_limit` set to the very
  thorough preset's value, so a single plane result never ends the search,
  and `tune_2plane_early_out_limit_correlation` 0.99, the value astc-encoder
  itself uses for normal maps. For the two channel bakes: normal and
  metallic-roughness.

Cost of `medium_dual_plane`: every block runs medium's full search (four partitions, 77 % of the
block modes, three candidates) with no early exit. Step 2 measured it ("Measurements"): a 2048 chain takes
4.1 s in Release on one thread, 4.8 to 6.5 times `medium` and about 19 times `fast`. Step 2's tests show the
dual plane blocks: their share of the blocks (`astcenc_get_block_info()`), where `medium` quits early the
config's share and PSNR gain over `medium`, and a PSNR floor the `fast` config stays under.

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

### M2. The scene chooses the family; automatic is BC where sampled

`Scene_settings::graph_bake_block_family`, enum `Graph_bake_block_family`:
`automatic` (the default), `bc`, `astc_4x4`. Row "Compressed Bake Family"
under "Texture Graph Bakes" in Properties; MCP `set_scene_settings`; the
struct's next version (8).

One function resolves it, `get_block_family(device, choice)`:

| Choice | Device samples both | Only BC | Only ASTC 4x4 | Neither |
|---|---|---|---|---|
| `automatic` | BC | BC | ASTC 4x4 | none |
| `bc` | BC | BC | ASTC 4x4 | none |
| `astc_4x4` | ASTC 4x4 | BC | ASTC 4x4 | none |

- A scene moves between machines with its choice: where the device samples
  only the other family the bakes are compressed in that one, and the stored
  choice stays as it is. Nothing is reported; the row shows why.
- The row: on a device that samples both, the three values. On a device with
  one family the combo is disabled and shows that family, with a tooltip
  naming the stored choice; a save writes the stored choice.
- Every caller of `get_block_family(device)` listed in "State of the source"
  resolves through the scene of the graph it serves; the store's one cached
  family goes, since two open scenes may differ.
- Change site: `Texture_graph_baker::on_bake_family_changed(scene_root)`,
  called by the row and by `set_scene_settings` beside
  `on_bake_format_changed()`. Each graph of the scene leaves its compression
  and requests a format update; a bake that left the GPU is encoded from its
  stored uncompressed item (`read_bake_source()`).
- Switching back finds the blocks: a block key names the block format
  (`make_graph_bake_use_key()`), so the items of both families lie side by
  side in the editor asset and the second switch reads them. Drop
  Unreferenced and the cache limit of a prepared run keep the resolved
  family's items (`collect_graph_bake_item_keys()`, `add_cache_uses()`).
- The material layout is the same in both families (the Layout column of
  decision D2), so a switch changes no material setting.
- A prepared run resolves the same way from the scene's settings; a Quest
  samples ASTC alone and gets it under every choice.
- Export under `graph_textures` `prepare` is unchanged: the target owns the
  format (`pc` BC, `quest` ASTC 4x4, decision D5), whatever the scene chose.
- The compress command's reply names the resolved family, as now.

The property is not Metal's: a Vulkan device that samples both families
(KosmicKrisp on the M4 Pro) gets it, encoded by mango on the
GPU, where ASTC `High` already writes dual plane blocks. Step 3 therefore
depends on none of the Metal steps.

Automatic stays BC first: three of the five slots are BC5 or BC4, a cheap
integer fit per channel that holds each channel in its own 8 bit endpoints,
and only base color and emissive need the slow BC7 encoder. ASTC is the
choice for a scene whose target is ASTC (what the Quest shows), at the cost
of astc-encoder on all five slots.

The device's answer has to be right for this, on Metal above all (step 1):
the ASTC rows enter the table (filterable in every Apple family column, absent
in Mac2), and BC is filterable where `supportsBCTextureCompression()` says so,
which adds the Apple silicon Macs of family Apple7 and Apple8. The M4 Pro
(Apple9) then reports both families from the table, not from a fallback.

### M3. CPU encodes of a bake run on the background executor

Measured by step 2 on one thread ("Measurements"), the Release figures of a
full chain: BC7 63 ms (1024) and 136 ms (2048), BC5 and BC4 under 80 ms, ASTC
`medium` 257 ms and 627 ms, ASTC `medium_dual_plane` 1.2 s and 4.1 s. Debug
(the third-party encoders are optimized there since step 2) takes 1.4 s and
4.6 s for `medium_dual_plane`. The Sponza run of
`doc/plans/mango_texture_compression.md` (72 chains of 4096 x 4096 to BC7,
404.7 s longer on the CPU encoder, Debug, on the glTF decode workers) predates
that optimization. Even the cheapest chain is several frames and a dual plane
2048 chain is 4 s, so the decision holds: a bake's CPU encode never runs on
the main thread while the editor draws.

- The store task and Export already encode on workers.
- `Bake_compressor::compress()` hands each encode to the background executor
  as a job that owns its layout pixels, and the finished blocks are installed
  on the main thread by the path that installs stored blocks (step 5).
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

For the bakes, decision M6 replaces this: their key names the scene's choice of
encoder.

Blocks of a CPU encoder and of a GPU encoder share the store key and the
Texture item key of the same bake. This is the rule in force:
`doc/editor/prepared_assets.md` ("The key names no encoder: the GPU
compressor and the CPU astc-encoder write interchangeable items") and
`doc/erhe/graphics.md` "Image reduction" (a cached reduction is valid
whichever encoder made it); on Vulkan one key already covers a GPU-made and a
CPU-made ASTC item, by the source's alpha. Format, size, level count and
layout are equal, so an editor asset or prepared scene made on one backend
loads on another without encoding again.

The key fields are unchanged. `c_bake_encode_recipe_version` goes up by one
in step 4, where the bakes take the CPU ASTC bake config: the CPU-made ASTC
items that exist (sources with alpha below one on Vulkan, every ASTC item
made on Metal) were encoded with the fastest preset and are made again. The
BC items keep their bytes, but the recipe is one number, so they are encoded
again once too. Both encoders are held to the same PSNR floors by the tests
of step 2. The glTF load-time reduction keeps the fastest preset and its own
cache key.

### M5. mango's kernels reach erhe through a header the fork exports

Ruled by the user (the words are at the top). Phase 2 takes the GLSL of
mango's compute kernels from a header of the fork `tksuoran/mango`, on a pull
request branch there, and erhe's CPM pin (`CMakeLists.txt`) is
a commit of it
(`doc/cmake_conventions.md`: the work happens in the clone the user prepares,
the user pushes, the pin moves once the commit is on GitHub). erhe carries no
copy of a kernel. The fork change is phase 2's unit 8 ("Fast path").

### M6. The scene chooses the encoder, and the key names the choice

The user, 2026-12-13, asked whether the ASTC items the CPU encoder stored are
to be encoded again: "Make different encoders (CPU and GPU) explicitly
selectable in Scene property". This replaces decision M4 for the bakes.

- `Scene_settings::graph_bake_encoder`, enum `Graph_bake_encoder`: `gpu` (the
  default) and `cpu`. Row "Compressed Bake Encoder" under "Texture Graph
  Bakes" beside the family; MCP `set_scene_settings`; the struct's next
  version. `cpu` encodes every bake with the CPU encoders on every backend;
  `gpu` uses the GPU encoder where the backend has one for the format and the
  source, else the CPU encoder (OpenGL, ASTC with alpha).
- The key of a compressed bake names the choice, not the encoder that ran: a
  scene finds its stored blocks on another backend or on the Quest without
  encoding again, and the items of both choices lie side by side, so a switch
  back reads them. Items stored before name no choice and are encoded again
  once.
- Change site and install as for the family (decision M2): each compressed
  graph of the scene leaves its compression and is compressed again with the
  new choice.
- Export encodes a missing item with the scene's choice.
- The glTF load-time reduction is not a bake and keeps its own chooser and
  cache key.

## Rulings

The user's rulings of 2026-12-13 on what earlier versions of this plan left
open:

- BC7 preset of bake encodes: ultrafast, shared with the glTF load, for
  milestone 1. Whether bakes take `basic` for BC7 is chosen from step 2's
  timing and PSNR, and lands with a recipe bump of its own.
- ASTC configs: "Use dual plane for 2 channel textures, not for base color
  for example". The dual plane config is for normal and metallic-roughness;
  the other slots take plain medium.
- The scene property of decision M2 is named, valued and defaulted as
  written there, and a choice the device lacks falls back silently, with the
  row showing why.

## Steps

Each step is one commit, checked with its own command alone (`AGENTS.md`
"When to run the slow test suites"). Editor runs and GPU tests use the Debug
trees `build_xcode_metal`, `build_xcode_metal4` and `build_xcode_vulkan`; the
scripts launch their editors with `--headless`.

1. `erhe::graphics`, Metal and Metal 4: the device's answer for block
   formats. `scripts/metal_format_tables/generate.py` gains the ASTC LDR rows
   from Apple's feature set tables (filter in every Apple family column,
   absent in Mac2) and both tables are generated again;
   `get_format_properties()` reports a BC format as filterable where
   `supportsBCTextureCompression()` is true, read once at device init beside
   `supports32BitFloatFiltering()`, and a block format the device lacks as
   unsupported. Test, `test_device_caps.cpp`: for BC7, BC5, BC4 and ASTC 4x4
   (UNORM and sRGB), a format reported as supported and filterable takes a
   one-block texture upload and a sample; the case logs which formats the
   device reports. Check: `erhe_graphics_gpu_tests --gtest_filter=Device_caps*`
   in `build_xcode_metal` and `build_xcode_metal4`; the log names both
   families on the M4 Pro.
2. `erhe::graphics`: the CPU encoders.
   BC5 and BC4: `src/erhe/graphics/CMakeLists.txt` moves
   `encoder/basisu_bc15_spmd.cpp` from the `ERHE_BASIS_ENCODER` list to
   `_basisu_standalone_sources`, with `BASISU_SUPPORT_SSE=0` on it;
   `image_encoder.cpp` gets a level encoder that gathers each 4 x 4 block
   with the edge clamp `encode_bc7_level()` uses and calls
   `basisu::bc_spmd::encode_bc5()` / `encode_bc4()` (scalar, `high_quality`
   true), after `bc_spmd::init()` once; the "has no CPU encoder" branch goes;
   the `Block_encode_format` comments read "R and G" and "R".
   ASTC: `Image_reduction::cpu_astc_effort` (`Cpu_astc_effort`, default
   `fast`) with the three configs of "ASTC dual plane on the CPU";
   `Astc_encoder` takes it. No caller sets it yet, so no stored byte
   changes. `CHANGELOG.md`.
   Tests, `test_image_encoder.cpp`: a BC5 and a BC4 chain have
   `get_reduced_byte_count()` bytes and the full level count; level 0 of the
   normal image of `test_block_compressor.cpp` decodes (in the test: two
   endpoints, eight values) within 41 dB over R and G, the floor of
   `Block_compressor_test.bc5_normal`; constant 0 and constant 255 decode
   exactly. ASTC `medium_dual_plane` on that normal image in the two channel layout: at
   least half of the blocks are dual plane (`astcenc_get_block_info()`) and
   the PSNR over R and G clears 42 dB, the CPU encoder's floor (astc-encoder
   reaches 44.7 dB at most on that image; the GPU `high` encoder's 45 dB is the floor of
   `Block_compressor_test.astc_4x4_normal_dual_plane`); `fast` writes a
   smaller share and stays under it. On the normal field stretched to 512,
   where `medium` quits early, `medium_dual_plane` has a larger share and a PSNR 1 dB above `medium`. A share or a floor that is not
   reached is reported with the figures, not tuned in the step.
   `test_block_compressor.cpp`: `reduction_encodes_levels_on_the_cpu`
   reduces with a null compressor to BC7, BC5, BC4 and ASTC 4x4 (`medium_dual_plane`) and
   holds the floors of the GPU cases (ASTC dual plane: the CPU's 42 dB) through `expect_psnr_floor()`, which
   decodes on the GPU where the device samples the format.
   `Image_encoder.DISABLED_encode_timing` logs the wall time and PSNR of one
   chain per format and effort at 1024 and 2048.
   Checks: `erhe_graphics_tests --gtest_filter=Image_encoder.*`;
   `erhe_graphics_gpu_tests --gtest_filter=Block_compressor_test.*` in
   `build_xcode_metal` and `build_xcode_metal4`; the timing case with
   `--gtest_also_run_disabled_tests` in Debug and Release, its figures
   written into "Measurements".
3. Editor: the scene property (decision M2). The enum definition and the
   `Scene_settings` field (codegen, version 8), the Properties row with its
   one-family state, `set_scene_settings` and the change site
   `on_bake_family_changed()`; `get_block_family(device, choice)` and its
   callers; the store resolves per scene. An MCP reply
   (`get_texture_graph_memory` of a scene) names the families the device
   samples and the resolved one. `editor_texture_graph_tests`: the table of
   decision M2, every cell.
   Smoke test: `section_compression` and `section_bake_format` run their
   compression checks once per family the device samples, setting the
   property (`COMPRESSION_POLICY` holds both families already); added checks:
   a switch to the other family reaches its formats with the material
   settings unchanged, the switch back installs stored blocks (the log's
   ", stored" lines, no encode), and a choice the device lacks resolves to
   the sampled family (on a device with one family).
   Check, on `build_xcode_vulkan` (KosmicKrisp, both families, the GPU
   encoder): `scripts/texture_graph_smoke_test.py --editor <tree>/bin/Debug/editor --only stored_bakes,bake_format,compression`.
   This step needs steps 1 and 2 only on Metal; on Vulkan it stands alone.
4. Editor: the gates and the bake effort. `can_encode_bake(format)` is true
   for every format `get_block_encode_format()` names and takes no
   compressor; `encode_bake()` loses its "needs the GPU block compressor"
   text and sets `cpu_astc_effort` by the slot's layout (two channels:
   `medium_dual_plane`, else `medium`); `c_bake_encode_recipe_version` goes up
   by one; `Texture_graph_baker::compress_bakes()` loses the `is_available()`
   return and `Bake_compressor` holds a `Block_compressor*`; the export gate
   and its text in `scene_export.cpp` go; `Graph_bake_store::can_encode()`,
   `start_task()` and `collect_graph_bake_item_keys()` follow the signature.
   The encode still runs where it runs today.
   Smoke test: the docstring names the backends; no expectation changes.
   Check: the step 3 command on `build_xcode_metal` and `build_xcode_metal4`,
   where it now runs both families. A failure of readback or of the
   compressed upload on Metal is fixed in the backend in this step, and
   reported.
5. Editor: encode jobs (decision M3). `Bake_compressor::compress()` without
   stored blocks reads the bake back, makes the layout pixels and records the
   refusal as now, then queues a job; the job runs `encode_bake()` on
   `App_context::background_executor` and owns everything it reads. A
   finished job requests one format update of its graph on the main thread;
   that update's `compress()` takes the job's blocks through the
   `Stored_blocks_lookup` seam and installs them when the node's bake serial
   and the scene's resolved family are still the job's, else drops them. The
   command waits for the jobs it queued. `get_async_status` counts graphs
   with jobs in flight, and the baker waits for its jobs before it is
   destroyed.
   Smoke test, `section_compression`: after a compressing format update the
   scene reaches the compressed formats by the existing `wait_formats()`
   loops; one added check reads `get_async_status` while a 1024 bake
   compresses and again when idle.
   Check: the step 3 command on both Metal trees.
6. Documents. `doc/erhe/graphics.md`: "GPU block compressor" (which backends
   have one), "Image reduction" (the four CPU encoders, the two efforts,
   where BC5 and BC4 come from), the Metal block format answer.
   `doc/editor/graph_texture.md` "Compressed bakes" and "Bake format": the
   property and its resolution table, the jobs, the command's wait, the line
   "Off Vulkan the compressor is unavailable" replaced by what runs there.
   `doc/plans/mango_texture_compression.md`: "Built" (`Block_compressor`
   "(Vulkan; the CPU encoders elsewhere)"), D2's family sentence, and the
   open point "the GPU ASTC path in the editor has run only in the export",
   which step 3 closes. Check: `python3 scripts/check_doc_links.py`.
7. Final pass of milestone 1, once, by the orchestrator: the full
   `erhe_graphics_tests`; `scripts/run_graphics_tests_metal.sh` and the same
   with `METAL_BACKEND=metal4`; the full `scripts/texture_graph_smoke_test.py`
   on both Metal trees and on the Vulkan tree; `editor_asset_tests` and
   `editor_texture_graph_tests`; `scripts/prepared_asset_verify.py` (it sets
   the scene's bake format); `build_xcode_none` builds `editor`;
   `src/example`, `src/hello_swap` and `src/power_deluxe` build. Then the user's
   windowed check: a 2048 material graph in a `native_compressed` scene on
   the windowed Metal editor stays interactive while its bakes compress, in
   BC and in ASTC, and the ASTC normal map looks right at a distance.

On the user's other machines: the Windows OpenGL tree (bakes now compress
there), the Android build, where `basisu_bc15_spmd.cpp` is compiled for the
first time, and a Mac of family Apple7 or Apple8 for step 1's BC answer.

## Fast path (phase 2)

A GPU encoder behind `Block_compressor` on Metal and Metal 4. Its largest
user is the glTF load-time reduction (Sponza: 601.9 s on the CPU encoders
against 197.2 s), then BC7 bakes; BC5 and BC4 need none.

| Option | What it takes | Assessment |
|---|---|---|
| A. mango's kernels through erhe's shader pipeline | The kernels are GLSL 450 compute shaders: a `sampler2D` read with `texelFetch`, one `std430` output buffer, a `push_constant` block, local size 8 x 8; BC7, BC4 / BC5 and ASTC `Fast` are one dispatch each. erhe compiles GLSL compute shaders for every backend already (glslang, then SPIRV-Cross to MSL on Metal: `res/shaders/*.comp`), so SPIRV-Cross translates them as a matter of course. The interface block is rewritten to erhe's binding rules (no push constants, the Metal texture and buffer index rules of `doc/erhe/metal_backend.md`); the kernel body is kept (decision M5). The implementation is a second `Block_compressor_impl` written against `erhe::graphics` (compute pipeline, buffers, a blocking submit), so one file serves Metal, Metal 4 and OpenGL | Recommended. BC7 first |
| B. A Metal codec in the mango fork | mango has no Metal layer; `TextureCompressor` and every `*_compute.cpp` are written against Vulkan handles. A Metal twin is a new backend in mango, twice (Metal 3 and the Metal 4 command model), maintained in the fork until upstream wants it | Most work, least reuse |
| C. Own compute shaders | Option A without mango's tested kernels | No reason while A is possible |

What decides the extent: the Release figures of step 2 (if a 2048 BC7 chain
on a worker is short enough for the user, phase 2 serves only the glTF load)
and quality, since mango's GPU BC7 writes mode 6 only - its PSNR against
`bc7e_scalar` is measured with the existing `Block_compressor_test` helpers
before the kernel is adopted. `ASTC High` (5642 lines, ten storage buffers,
tables generated on the host) is the large port; whether it follows BC7 is
decided from step 2's ASTC timing, since the property makes ASTC a family a
Mac user picks.

### The fork change (unit 8)

Waits for the clone of the fork the user prepares; the coder commits there
and the user pushes and opens the pull request.

- Today each kernel is a string private to its `*_compute.cpp` in
  mango-vulkan-codec: `kBc7Source` (`bc7_compute.cpp`), `makeBc4Source()` and
  its BC5 and BC3 siblings over `kBc4Helpers` (`bc4_compute.cpp`),
  `kAstcSource` (`astc_niepp_compute.cpp`, ASTC `Fast`). Each starts with its
  interface - `#version 450`, the local size, `sampler2D uSrc`, the `Blocks`
  storage buffer, the `push_constant` block - and continues with helpers and
  `main()`.
- The change splits each of these strings at that seam into `interface` and
  `body`, and moves both into a new pair: `include/mango/image/block_kernels.hpp`
  (declarations) and `source/mango/image/block_kernels.cpp` (the strings),
  compiled into the target `mango-image`. That target holds mango's CPU
  block codecs, has no Vulkan in it, is built in every erhe tree (the
  graphics GPU tests link it on Metal) and is already a dependency of
  mango-vulkan-codec, whose `*_compute.cpp` then compile
  `interface + body` and behave as before.
- The exported interface, the smallest that suits erhe: one accessor per
  kernel (BC7, BC4, BC5, BC3, ASTC `Fast`) returning a `Block_kernel` of
  two `std::string_view` - `interface_glsl`, the Vulkan declarations mango
  uses (`interface` is a `<windows.h>` macro), and `body_glsl`, plain GLSL
  with no `#version`, no `layout` and no Vulkan type -
  and, as a comment per kernel, the contract of the body: the names it reads
  (`uSrc`, `blocks[]`, the parameter block's instance name and members, the
  local size it assumes).
- erhe (unit 9) writes its own interface and appends `body` unchanged: the
  parameter block becomes a uniform block of the same instance name and
  members, backed by a small uniform buffer, since `erhe::graphics` has no
  push constants; `uSrc` and `Blocks` are declared by erhe's sampler and
  storage block rules (`doc/erhe/metal_backend.md` for the Metal indices).
  `erhe::graphics` links `mango-image` privately where it builds this
  implementation.
- Fit for upstream: all of it. It is a split and a move with no change of
  behaviour, and it lets any backend reuse the kernels; the same commit is
  offered to t0rakka/mango, and erhe returns to an upstream pin when it and
  the two fixes of `doc/plans/mango_texture_compression.md` "Upstream
  issues" are merged.
- Licenses (t0rakka/mango#59). The kernels name their origins in the comments
  above them: BC7 from bc7enc (MIT or Unlicense) by way of ArmorPaint (zlib),
  BC4 / BC5 / BC3 mango's own (zlib), ASTC `Fast` from niepp/astc_encoder
  (MIT). Those comments move with the strings into `block_kernels.cpp`. The
  file they point to, `info/LICENSE-ASTC.md`, is absent upstream; the pull
  request says so and leaves writing it to upstream, as ruling D1 has it.
  ASTC `High` (Arm astc-encoder, Apache-2.0, with host-side tables) is not
  exported by this change; exporting it is part of the unit that ports it.

### Compute path on Metal (for unit 9)

Read from the source on 2026-12-13, nothing run:

- Smallest examples: `make_probe()` in `test_resource_barriers.cpp` (compute
  `texelFetch`, storage buffer, host readback) and `test_compute_ubo.cpp` (a
  uniform and a storage block in one dispatch). A shader is built from a
  string in memory (`Shader_stages_create_info::shaders`, wrapper
  `Gpu_test::make_compute_program`); erhe emits `#version`, the sampler and
  the blocks from the bind group layout and `interface_blocks`, so the source
  is the kernel's body alone. Names have to match the body: the sampler
  `uSrc`, the `Blocks` buffer and the parameter block's instance name.
- No push constants; uniform and storage blocks take Metal buffer indices
  0 - 12 (`doc/erhe/metal_backend.md`).
- Threads: `get_command_buffer()`, the submits and
  `Device::submit_command_buffer_and_wait()` assert no main or render role on
  Metal and Metal 4; texture and buffer creation is allowed on any thread by
  the tables of `doc/erhe/metal_backend.md`. No test does this on a worker
  while frames run: the unit adds one. A worker needs its own
  `Scoped_transient_object_pool` and the compressor its own command buffer
  thread slot (3 - 5 are free; 7 is the synchronous readback of the main
  thread) with a mutex around the calls, as Vulkan's serializes.
- A command buffer allocated on a worker is charged to the frame current at
  its allocation: check frame retirement against a long encode that crosses
  frame ends.
- The source goes into a `format_8_vec4_unorm` texture, so sRGB codes reach
  the encoder unchanged. The compressor is made right after the `Device` in
  `editor.cpp`; compile the shader on the first encode, as Vulkan does.
- `test_block_compressor.cpp`: nine cases skip on `!is_available()` and become
  the gate on Metal; the ASTC ones are gated on `can_encode()`,
  `unavailable_off_vulkan` goes or inverts, and the never-written texture case
  depends on what Metal tracks as a texture's layout.

Contract of the bodies as built (`mango::image::getBc7Kernel()`,
`getBc4Kernel()`, `getBc5Kernel()`, `getBc3Kernel()`, `getAstcFastKernel()`):
`uSrc` (`sampler2D`, `texelFetch` of level 0), `blocks[]` (`uvec4`, `uvec2`
for BC4), local size 8 x 8 x 1, `gl_GlobalInvocationID`; the parameter block
is `u` (width, height, blocksX, _pad) for BC7 and ASTC `Fast`, `pc` (width,
height, blocksX, channel, refinements) for BC4, BC5 and BC3. None uses
specialization constants, shared memory or extensions.

### ASTC High, what a port takes

A survey of `source/mango/vulkan/compress/astc_arm_compute.cpp` in the mango
clone, read only; line numbers are of de944e4a.

- One GLSL source of about 4600 lines, compiled once per pass and block size
  with defines in a preamble (`DIM_X`, `DIM_Y`, `SIZE_INDEX`, `PASS` and
  tuning values, :5067). No specialization constants, no subgroups, no shared
  memory; `GL_EXT_control_flow_attributes` is required (:57).
- Seven passes: setup, sweep, rank, scan, scatter, refine, select (:5472),
  with a barrier between them; scan and scatter are skipped with one
  candidate (:5475). Groups of 64; the dispatch sizes are at :5462.
- Ten storage buffers and the source texture at bindings 0 - 10 (:111):
  `Blocks`, `Tables`, `Debug`, `Candidates`, `Results`, `Records`, `Partial`,
  `Bins`, `Order`. Scratch is chunked to 256 MiB (:1905, :5400), so an image
  runs in several chunks and no buffer grows with it.
- Push constants of 36 bytes (:182): width, height, blocksX, effort, ntop,
  blockBase, blockCount, groups, slots. They become a small uniform buffer.
- Host tables: one buffer of `kTableWords` words filled by `buildTables()`
  (:4855) from data generated out of astc-encoder (`src/gen_astc_arm_tables.py`).
- Dual plane is part of the candidate set at every effort (`KDUAL`, :1591);
  nothing has to be switched on.
- To export beside the source: `buildTables()` and `kTableWords`, `kTopCount`,
  `kSlotCount`, `kSizes`, the chunk and scratch formulas and the pass table.
- It runs on native Metal. A standalone probe (2026-12-13, M4 Pro, Metal 3,
  4 x 4, `High` = effort 0, one candidate) translated the passes with erhe's
  SPIRV-Cross options and ran the encode; the kernel needs no change but its
  push constant block. Of the 4096 blocks of each of mango's two 256 x 256 test
  images, 0 and 3 differ from its KosmicKrisp references.

| Bump field, two channels | GPU `High` | CPU `medium_dual_plane`, one thread |
|---|---|---|
| 2048 level 0 | 11.5 ms, 61.0 dB | 2859 ms, 59.3 dB |
| 2048 chain | 16.5 ms | 4.1 s |
| 128, level 0 | 48.4 dB | 42.7 dB |
| dual plane share, 2048 / 128 | 0.91 / 1.00 | 0.79 / 0.94 |

  GPU times are command buffer times of one submit, without upload and
  readback. The five pipelines `High` uses take about 1.5 s to create cold.
- Traps for the port: these kernels follow erhe's global `spirv_optimization`,
  which makes them slower (a 2048 chain 72 against 37 ms; off by default, on
  under `--benchmark`); `select` references the
  `Debug` buffer even when unused, so it is bound as a 16 byte dummy or
  dropped; `Bins` is zeroed once before the first chunk when there is more
  than one candidate; scratch is about 420 bytes per block (110 MB at 2048).
- The kernel encodes RGB and writes alpha 255: sources with alpha stay on the
  CPU, as `reduce_rgba8_image()` does on Vulkan.

Phase 2 units, briefed when it starts:

- 8. The fork change above (`sonnet`: a mechanical split with the files and
  the interface named; check: the fork's own encode tests in its clone, then
  erhe's `Block_compressor_test.*` on `build_xcode_vulkan` at the new pin).
- 9. The BC7 kernel and the compute implementation (`opus`: backend path,
  binding rules, blocking submit and the texture source contract),
  `Block_compressor_test.*` running on Metal and Metal 4.
- 10. The further kernels on the pattern of 9, only those the measurements
  ask for (`sonnet` for BC5 / BC4 and ASTC `Fast`, `opus` for ASTC `High`).
- 11. Documents and the final pass.

## Harness

`doc/agents/orchestration_harness.md` governs roles, briefs, reports, review
and integration; this section holds only what is specific to these steps. A
unit is one step; a brief copies the step's text and names the sections
(M1 - M4, "ASTC dual plane on the CPU") the step refers to.

| Step | Coder | Lane | Why this model |
|---|---|---|---|
| 1 | `sonnet` | graphics | the rows, the query and the test are given; the generator shows the pattern |
| 2 | `sonnet` | graphics | the source file, the functions, the config values, the tests and their floors are given; a missed floor is reported, not solved |
| 3 | `opus` | editor | the family becomes per scene in the store, the change site re-encodes released bakes, the row has a device-dependent state |
| 4 | `sonnet` | editor | a signature change, removals and two set values at named sites; a Metal backend failure is reported, then fixed on the orchestrator's word |
| 5 | `opus` | editor | ownership and threading of the jobs, the install through the stored blocks seam, shutdown |
| 6 | `sonnet` | editor | documents, from this plan and the coders' report lines |
| 7 | orchestrator | editor | runs the final pass itself |

- Lanes: the graphics lane (steps 1, 2) is a worktree
  (`git worktree add ../erhe-lane-graphics -b local/lane-graphics`) with its
  own `build_xcode_metal` and `build_xcode_metal4`, of which it builds the
  graphics test targets only, while the main clone carries the bake mip
  plan; it starts no editor. The editor lane (steps 3 - 6) is the main
  clone, one coder at a time, in order.
- Scouts, `sonnet`, each before the brief it serves. Before step 3: every
  reader of `Graph_bake_store::get_family()` and of a `Block_family` member
  today, and how a node leaves its
  compression (`leave_compression()`, `drop_compression()`) and gets a
  released bake back. Before step 5: how a finished background task reaches
  the main thread in the editor (`Graph_bake_store::update()` polls
  `Background_task::is_done()`; whether a thread-safe main-thread queue
  exists), and what the two output nodes' `compress()` keep between calls.
  Steps 1, 2 and 4 need no scout: "State of the source" and the step texts
  name the sites.
- Fable medium reviews, two, each over the commits since the last one. R1
  after step 3: the Metal answer, the encoders (block gathering, edge
  blocks, the ASTC config against the figures of "Measurements"), and the
  property (resolution, the per scene store, the switch and the switch
  back). R2 after step 5: what the removed gates still guarded, the recipe
  bump, and the jobs (what a job owns, the serial and family check, the
  command's wait, shutdown). At R1 and R2 `build_xcode_none`, `src/example`,
  `src/hello_swap` and `src/power_deluxe` build. Phase 2 has R3 after its unit 9.
- Each brief states: the build tree and its editor path, `ERHE_MCP_PORT`
  when the user's editor may be running (`doc/agents/editor_runs.md`), the
  step's own check and nothing wider, and that timing and PSNR figures are
  reported, never asserted beyond the floors the step names.

Token use: four of the six coded units run on `sonnet` because this plan
names their sites, interfaces, values and tests; `opus` is spent on the two
units that decide structure (3, 5); Fable reads two groups in place of six
diffs; two scouts replace the orchestrator reading the baker, the store and
the nodes; the graphics lane builds test targets, not the editor.

## Measurements

Step 2, 2026-12-13, M4 Pro, `build_xcode_metal`, one thread, one chain of the
two channel normal image (`Image_encoder.DISABLED_encode_timing`: R and G
carry a bump field, B zero, the 128 x 128 field of the tests stretched to
the size; PSNR over R and G of level 0, R for BC4, BC7 has no decoder in that
test). The Debug column is with the encoder sources optimized (`-O2`, since
this step; before it ASTC took 60 - 100 times Release: 372 s for a 2048
`medium_dual_plane` chain); Debug ran at load average about 6, Release at about 2.

| Chain (ms) | 1024 Debug | 1024 Release | 2048 Debug | 2048 Release |
|---|---|---|---|---|
| BC7 ultrafast | 178 | 63 | 639 | 136 |
| BC5 | 144 | 22 | 569 | 79 |
| BC4 | 133 | 11 | 530 | 46 |
| ASTC `fast` | 179 | 68 | 658 | 214 |
| ASTC `medium` | 372 | 257 | 1079 | 627 |
| ASTC `medium_dual_plane` | 1371 | 1236 | 4612 | 4075 |

PSNR of level 0 (dB) and the dual plane share of the ASTC blocks, same run:

| | 1024 | 2048 |
|---|---|---|
| BC5 | 55.9 | 61.1 |
| BC4 | 55.2 | 59.4 |
| ASTC `fast` | 49.0, share 0.001 | 53.2, share 0 |
| ASTC `medium` | 53.6, share 0.30 | 54.4, share 0.07 |
| ASTC `medium_dual_plane` | 55.7, share 0.70 | 59.3, share 0.79 |

On a smooth image `medium` takes the single plane early out (its 52.9 dB
target) and writes few dual plane blocks; `medium_dual_plane` writes most of
them and gains 2 to 5 dB for 4.8 to 6.5 times `medium`'s time.

The 128 x 128 normal image of `Block_compressor_test` (denser detail), level
0, CPU:

| Config | Dual plane share | PSNR R, G |
|---|---|---|
| `fast` | 0.498 | 37.8 |
| `medium` | 0.939 | 42.73 |
| `medium_dual_plane` | 0.939 | 42.73 |
| thorough | 0.922 | 43.8 |
| very thorough and exhaustive | 0.922 | 44.7 |

astc-encoder reaches 44.7 dB at most on this image, at any preset (checked
with a standalone program over the same sources), so the 45 dB of
`Block_compressor_test.astc_4x4_normal_dual_plane` is the GPU `high` encoder's;
the CPU encoder's floor is 42 dB, and the share of `medium_dual_plane` clears 0.5.
On the field stretched to 512, where `medium` quits early (512 x 512, level
0): `medium` share 0.55 and 52.3 dB, `medium_dual_plane` share 0.77 and 53.5 dB.
BC7 ultrafast 43.8 dB (the color image, floor 40), BC5
43.2 (floor 41), BC4 42.2 on R, ASTC `medium` 45.8 on the color image (floor
44).

## Later

- A level's block rows spread over workers (astc-encoder's own thread
  interface, independent `bc7e_scalar` rows), which shortens the compress
  command's wait.
- The glTF load-time reduction and the prepared assets' Basis levels on the
  CPU ASTC bake config, for normal maps.
- The open points of `doc/plans/mango_texture_compression.md` "Remaining"
  stay there.

## Experiments from bc7f

Proposed work; none of it is started, and units 9 and 10 come first. Read on
2026-12-13 at the user's request. Sources:

- Rich Geldreich on an independent port of bc7f:
  <https://richg42.blogspot.com/2026/12/independent-verification-of-bc7fs.html>,
  the port's measurements <https://www.shader.jp/blog/bc7-analytical-encoding-direct3d12/>
  and code <https://github.com/shaderjp/BC7AnalyticalEncoder> (HLSL, D3D12,
  Shader Model 6.6).
- The algorithm:
  <https://richg42.blogspot.com/2026/01/bc7f-new-real-time-analytical-bc7.html>
  and the Basis Universal wiki page "Transcoder Internals: Analytical Real
  Time Encoders and Transcoders".
- <https://subquantumtech.com/bc7f_mathematical_analysis.pdf>: a ChatGPT
  analysis of the equations; by its own words nothing in it was compiled or
  measured. Its improvement ideas are hypotheses.

### What it is

bc7f predicts the error of each BC7 mode from statistics of the block instead
of encoding every candidate, then encodes one (or the best two, "partial").
The prediction is the sum of three terms: the residual of the line fit (the
trace of the covariance less its largest eigenvalue), endpoint quantization
noise, and index quantization noise, which grows with the squared length of
the line. A two subset partition is found by splitting the texels on the sign
of their projection and taking the legal mask with the fewest differing bits.
The endpoints get one closed form least squares refit.

The port's figures, on an RTX 4070 for one 1024 x 1024 photo (RGB PSNR):

| Encoder | GPU ms | dB |
|---|---|---|
| bc7f analytical | 0.147 | 45.57 |
| bc7f partial | 0.400 | 45.67 |
| DirectXTex Quick | 0.539 | 44.03 |
| DirectXTex Full | 16.075 | 46.22 |

Its weak inputs are data textures: 50.8 against 54.9 dB (Full) on a normal
map, 50.8 against 60.9 dB on an occlusion-roughness-metallic map. It was
compared with DirectXTex only, not with `bc7e` or a mode 6 encoder like ours.

### What it means here

- The C++ bc7f is already in erhe's build: the pinned basis_universal has
  `basist::bc7f` in `transcoder/basisu_transcoder.cpp`, with flags from mode 6
  alone to every mode, and `fast_pack_astc()`, an ASTC 4x4 encoder from the
  same analysis. Measuring it takes a test case, not a dependency.
- mango's BC7 kernel (`getBc7Kernel()`) fits a principal axis, takes the
  extreme projections as endpoints and stops. Read from its source: it has no
  least squares refit; it chooses each P-bit from the endpoint's own rounding
  error; it chooses indices by a luma weighted error (512 : 103 : 18 for
  luma, Cr, Cb), which is wrong for data textures and costs RGB PSNR; its
  axis iteration starts from a fixed all positive vector, which converges
  badly where channels are anticorrelated. Opaque blocks decode to alpha 254.
- BC7 carries base color and emissive in the bakes; normal and
  metallic-roughness are BC5 there. The glTF load-time reduction writes BC7
  for every slot, so the data texture cases matter there.
- The speed is not the reason to do this: a 2048 chain takes 33 ms with the
  present kernel, upload and readback included. The gain to look for is
  quality, where the kernel is 0.5 to 2.5 dB under `bc7e_scalar` ultrafast.

### Experiments, in order

- X1. Measure first, on the CPU. `Block_compressor_test`'s disabled quality
  case gains `fast_pack_bc7_auto_rgba()` at `cPackBC7FlagDefaultFaster`,
  `cPackBC7FlagDefault` and `cPackBC7FlagDefaultPartiallyAnalytical` beside
  the GPU kernel and `bc7e_scalar` ultrafast, on the test images and the
  Sponza textures by kind (color, color with alpha, normal,
  metallic-roughness): RGB and alpha PSNR, the share of each mode, and one
  thread time. It answers two questions: what a port could gain on our
  content, and whether bc7f should replace ultrafast as the CPU BC7 encoder.
- X2. Improve the mode 6 kernel: plain RGBA error for the indices, one least
  squares refit with the indices fixed and a second index pass, the P-bit pair
  chosen by block error, the axis started from the covariance column with the
  largest diagonal. Each change is measured alone. Small, and it helps every
  block whichever mode selection follows. A P-bit of one for opaque blocks
  (alpha 255) is measured separately, since it costs color precision.
- X3. Modes 4 and 5 for blocks whose alpha does not follow the color, chosen
  by channel correlation as bc7f does: the two worst of 14 Sponza textures
  are the ones with alpha.
- X4. A port of bc7f's whole analytical selection to the GLSL kernel (modes 1
  and 3, 0 and 2, 7), only if X1 shows a gain that X2 and X3 leave. Ported
  from the C++ of the pinned basis_universal (Apache-2.0), which is also the
  reference to compare blocks with; the HLSL port differs from it in part of
  the blocks by its own account. "Partial" is the same kernel with two
  candidates encoded.
- X5. `fast_pack_astc()` beside astc-encoder's `fast` and `medium` on the CPU,
  for ASTC sources with alpha, which ASTC `High` does not encode, and for the
  glTF load-time reduction.

Rules for all of them: a changed kernel lives in the mango fork (decision M5)
and serves Vulkan and Metal alike, so both backends keep equal quality; a
kernel that is adopted bumps `c_bake_encode_recipe_version`; Vulkan is
measured on KosmicKrisp. Modes are judged by selection regret (the error of
the chosen mode less that of the best one) as well as PSNR, since a wrong
choice matters only by what it costs.
