# mango as an external dependency, GPU texture compression

Status: proposed

Extends `doc/erhe/graphics.md` (image encoders, Vulkan backend) and
`doc/editor/graph_texture.md` (the baked output of a texture graph).

## Goal

1. mango (upstream `t0rakka/mango`, fork `tksuoran/mango`) is usable from
   an external CMake project the way erhe uses its other dependencies:
   fetched with CPM, built as a subproject, static, with only the targets
   the consumer asks for.
2. erhe fetches mango that way and the vendored subset `src/mango/` is
   removed.
3. erhe compresses textures on the GPU with
   `mango::vulkan::TextureCompressor`, running on the instance, device and
   graphics queue that `erhe::graphics` created. First user: the baked
   output of a texture graph, compressed when a scene loads. Second user:
   the glTF load-time reduction (`reduce_rgba8_image`).
4. Quest is the primary target. Every user of the compressor takes the
   block family as a parameter, BC or ASTC 4x4, and the ASTC results use
   dual plane blocks where two channels are independent (normal,
   metallic-roughness). Quest data is built on the desktop by the headless
   editor (`doc/editor/prepared_assets.md`, target `quest`); the device
   encodes only graph textures kept under the export setting of D5.

## Facts the steps rely on

mango (read at upstream `9cc6fbfe`):

- `mango::vulkan::TextureCompressor` has a constructor taking
  `VkPhysicalDevice`, `VkDevice`, `VkQueue`, the queue family index and a
  `mango::vulkan::Allocator`. It creates its own command pool, compute
  pipelines, descriptor pools and samplers.
- `CompressRequest` takes a source `VkImage` + view in
  `SHADER_READ_ONLY_OPTIMAL` or host pixels, and encodes one level per call.
  `CompressOutput::Image` returns a `VkImage` + `VmaAllocation`;
  `CompressOutput::Blocks` returns the block bytes.
- Formats: BC1, BC3, BC4, BC5, BC6H, BC7 (mode 6), ETC2, EAC, ASTC
  (`CompressEffort::Fast`: 4x4 single partition; `High`: the Arm encoder).
- ASTC `High` (`astc_arm_compute.cpp`) searches one partition, two
  partitions and one partition with dual weight planes, the second plane on
  one of R, G, B, and keeps the lowest error; a caller does not force a
  mode. `Fast` (`astc_niepp_compute.cpp`) is single plane only. Both encode
  RGB only: the Arm shader is built with `HAS_ALPHA 0`, endpoint modes CEM 8
  and CEM 9, so alpha decodes as one.
- `CompressOutput::Blocks` needs only `canEncode`, so a desktop device that
  does not sample ASTC still produces ASTC blocks.
- Each codec compiles its GLSL with glslang on first use
  (`mango::vulkan::Compiler`); pipelines are created without a pipeline cache.
- The compressor needs from the rest of mango: `Time::us` (mango-core) and
  `image::TextureCompression::getBlockBytes` (mango-image).
- All codecs share one shader interface: binding 0 `sampler2D`, binding 1 a
  storage buffer of blocks, push constants `{width, height, blocksX, ...}`.

erhe:

- `src/mango/` is a trimmed old copy (core, filesystem, math, simd) with a
  hand-written `CMakeLists.txt`. Its one user is
  `erhe_graphics/image_loader_wuffs.cpp` (`mango::filesystem::File`).
  `doc/android.md` records the Android patch in that CMake file.
- The Vulkan backend loads Vulkan with volk (`VK_NO_PROTOTYPES`), owns one
  `VmaAllocator` (`vma_usage.cpp` compiles `VMA_IMPLEMENTATION`) and guards
  its single graphics queue with `Device_impl::get_queue_mutex()`.
- `Texture_create_info::wrap_texture_name` wraps an external `VkImage`
  without owning it.
- The texture graph output node bakes a single-level texture.
- CPU encoders today (`doc/plans/memory_budget.md` step 6): 1024 x 1024 with
  mips on one thread, BC7 236 ms, ASTC 4x4 746 ms.

## Blockers

Each blocker is an upstream issue; the step that resolves it opens the PR.

| Id | Blocker | Issue | Step |
|---|---|---|---|
| B1 | The top-level CMake file assumes mango is the top-level project: `BUILD_SHARED_LIBS` default ON, unprefixed options, examples / tools / tests ON, `find_package(glslang CONFIG REQUIRED)` | t0rakka/mango#53 | M1 |
| B2 | Sources are collected with `FILE(GLOB)` (42 calls), so a target is "every file in the directory" | t0rakka/mango#54 | M2 |
| B3 | `mango-vulkan` contains and links the window system, swapchain and fonts; the compressor cannot be taken alone | t0rakka/mango#55 | M3 |
| B4 | mango calls Vulkan through the `<vulkan/vulkan.h>` prototypes; inside a volk application the same symbols are function pointers | t0rakka/mango#56 | M4 |
| B5 | `mango::vulkan::Allocator` always creates its own `VmaAllocator` and compiles `VMA_IMPLEMENTATION` (duplicate `vma*` symbols in a static link) | t0rakka/mango#57 | M5 |
| B6 | mango submits with `vkQueueSubmit` + `vkQueueWaitIdle` on the caller's queue, bypassing the caller's queue lock | t0rakka/mango#58 | M6 |
| B9 | mango-core and mango-image require zlib, zstd, libdeflate and lcms2 with no option to turn them off, and look fmt up with `find_package` even when the consumer has an `fmt::fmt` target (two fmt versions in one binary) | t0rakka/mango#66 | resolved upstream (#67) |
| B10 | `CompressRequest::sourceLinear` is documented but never read, so an sRGB device source is encoded from linear values. erhe refuses sRGB texture sources and passes host pixels instead; no step waits for a fix (user, 2026-12-06: left to the maintainer) | t0rakka/mango#68 | none |
| B8 | The ASTC encoders write no alpha (no RGBA or luminance-alpha endpoint modes). Until mango encodes alpha, an ASTC target whose source has alpha below one goes to erhe's CPU astc-encoder path (D2); no step waits for a fix (user, 2026-12-06: left to the maintainer) | t0rakka/mango#69 | E4 fallback |
| B7 | `compress/block_image.hpp` says "For internal use only"; the `info/LICENSE-*.md` files the shaders cite are absent | t0rakka/mango#59 | upstream answers; no step waits for it ("Decisions" D1) |

## Harness

`doc/agents/orchestration_harness.md` applies. This section states what
this plan sets differently to keep token use low.

### Roles and models

| Role | Agent | Used for |
|---|---|---|
| Orchestrator | the interactive session, `opus` | Briefs, gate re-runs, commits, PRs, this document |
| Advisor | `general-purpose`, `model: fable`, for one question | A design question the orchestrator cannot settle from this document, or a coder stuck on a gate; the answer goes back to the coder with `SendMessage` |
| Scout | `Explore`, `model: haiku` | A lookup whose answer is a list of locations |
| Mechanical coder | `general-purpose`, `model: sonnet` | Steps whose result a script proves: CMake rewrites, list conversion, dependency switch, file removal, measurement runs |
| Design coder | `general-purpose`, `model: opus` | Steps with API or threading decisions: Vulkan entry points, allocator, queue hook, the erhe backend class, the texture graph and glTF users |
| Reviewer | `general-purpose`, `model: fable`, `effort: medium`, report only | The four reviews of "Review points" |

The step tables name the coder of each step.

### Token rules

- The orchestrator reads no mango source. A brief carries the step text,
  the issue number (`gh issue view <n> -R t0rakka/mango`) and the gate
  commands; "Facts the steps rely on" holds what the briefs need.
- A brief is at most 30 lines; a coder report at most 40 (harness format).
- Stacked steps go to one agent: the coder of M1 receives M2 and M3 with
  `SendMessage`, the coder of M4 receives M5 and M6, the coder of E2
  receives E3. The agent keeps the files it has read; a new agent starts
  only where the table changes the model.
- Every step has a gate that a command decides (below). A step whose gate
  passes is committed on its branch without a model review; reviews happen
  only at the review points.
- The reviewer receives the branch range (`git diff <base>..<head>`), the
  issue numbers and the checklist of its review point, and returns ranked
  findings in at most 30 lines. Fixes go to the coder with `SendMessage`;
  the same reviewer checks the fix diff only.
- Build and test output stays with the coder. The orchestrator re-runs one
  gate per review point, the one with a one-line result.
- mango builds use Ninja and build only the targets a step names. The
  Vulkan headers and loader come from the Vulkan SDK (`CMAKE_PREFIX_PATH`;
  the SDK path of the machine is in `memory-bank/local/`). glslang comes
  from CPM, as in erhe: the same repository and commit as the top-level
  `CMakeLists.txt` of erhe, with `ENABLE_OPT OFF` unless mango's compiler
  needs the optimizer.
- The session runs in an erhe worktree on a local feature branch, and
  phase M runs on feature branches of the mango fork clone, reached with
  `git -C <mango clone>` and absolute paths. Nothing reaches erhe `main`
  until G-erhe-final passes; the feature branch is then cherry-picked or
  fast-forwarded into `main`. During phase E the erhe build reads mango
  from the fork clone (`CPM_mango_SOURCE`) until M7 gives a commit to pin.
- Controlled handoff points (`/clear` after writing "State"): after M7 and
  after E3.

### Gates

| Gate | Command result that passes |
|---|---|
| G-standalone | mango configures and builds at top level with its default options, static and shared |
| G-fileset | The set of compiled source files per target, read from `compile_commands.json`, equals the set before the step (a Python script in the fork, `tools/` or `tests/`, prints the difference; empty passes) |
| G-consumer | `tests/consumer/` in mango: a CMake project that fetches glslang and volk as targets, sets `VK_NO_PROTOTYPES`, does `add_subdirectory(<mango>)` with only the codec target, compiles its own `VMA_IMPLEMENTATION`, and links a program that constructs `TextureCompressor`. It configures, builds and links with no duplicate or undefined symbols, and its build tree contains no example, tool or test of mango |
| G-encode | `mango_encode_check --compare <dir>` of M0, built as the step under test builds it, exits 0 against the reference bytes M0 wrote on the same device |
| G-ci | The fork's `ci.yml` run of the pushed branch is green (the Windows and Linux builds no local gate covers) |
| G-erhe-build | `editor`, `example`, `hello_swap`, `hextiles` build in `build_xcode_vulkan` and `build_xcode_metal_headless` |
| G-erhe-test | The named `erhe_graphics_tests` cases pass (`--gtest_filter`) |
| G-erhe-final | `ctest -L "gpu|editor"`, `scripts/texture_graph_smoke_test.py`, `scripts/check_doc_links.py`, and the CI workflows (`build.yml`, `tests.yml`) on the pushed branch for Windows, Linux and Android |

### Review points

| Review | After | Range | Checklist |
|---|---|---|---|
| R1 | M3 | the CMake stack (M1 - M3) | Standalone behavior unchanged; option names and defaults; no file dropped from or added to a target; generator expressions and install rules still valid |
| R2 | M6 | the Vulkan stack (M4 - M6) | Default build calls the same Vulkan functions as before; no path creates a second `VmaAllocator` when one is adopted; every submit goes through the hook; fence lifetime; no behavior change for `VulkanContext` users |
| R3 | E3 | the erhe backend commits | `AGENTS.md` rules (class, explicit types, no boolean arguments, logging, no per-frame work); queue mutex held only for the submit; resource lifetime against the device frame; non-Vulkan backends build and report unavailable |
| R4 | E5 | the erhe user commits and documents | Compression is driven by the load bake and the command, never polled; the slot policy function is the only place that names formats; an edit restores the uncompressed state; documents state the present |

## Phase M: mango (fork clone, branches off `upstream/main`)

Work happens in the fork's clone (`doc/cmake_conventions.md` "Fork work
happens in the dedicated clone"). One branch per issue, pushed to
`tksuoran/mango`; the CMake branches stack (M1 <- M2 <- M3) and the Vulkan
branches stack (M4 <- M5 <- M6) on M3, because they edit the same files.

| Step | Work | Coder | Gate |
|---|---|---|---|
| M0 | Baseline, on a branch of its own that every later branch starts from. `examples/vulkan/vkcompress` is a windowed viewer, so M0 adds `tests/encode/`, a CMake project of its own (not part of mango's build) with three executables over one small static library (instance and device creation, generated test images: a color gradient, a two channel normal map stored as X in R, Y in G). `mango_encode_bench` prints per codec the first-use time (shader compile + pipeline) and the `Blocks` encode time for 1024 x 1024. `mango_encode_check` encodes the 256 x 256 images to BC7, BC5 and ASTC 4x4 and either writes the block bytes (`--write <dir>`) or compares them (`--compare <dir>`, exit code 0 on equality). `mango_encode_quality` prints, for ASTC 4x4 `High` on the normal map, the PSNR against `Fast` and against the CPU astc-encoder (fetched with CPM as in erhe) and the share of dual plane blocks. The project fetches glslang with CPM and does `add_subdirectory(<mango>)`; because unmodified mango calls `find_package(glslang CONFIG REQUIRED)`, the project writes a `glslang-config.cmake` into `CMAKE_FIND_PACKAGE_REDIRECTS_DIR` that maps the call to the fetched targets (M1 removes the need). M0 records the per-target compiled file sets for G-fileset | sonnet | The bench and quality numbers are in "Measurements"; the reference bytes are written to an untracked directory named in "State"; a codec that fails to compile or encode on this driver is listed in "State" before M1 starts |
| M1 | #53. `MANGO_`-prefixed options whose defaults come from top-level detection; `BUILD_SHARED_LIBS` left to the consumer; existing targets used before `find_package`; install rules optional; `tests/consumer/` created with a core-only link | sonnet | G-standalone, G-fileset, G-consumer (core only) |
| M2 | #54. Every `FILE(GLOB)` replaced by an explicit list per target, generated from the M0 file sets; platform and option files in `if()` blocks | sonnet (same agent) | G-standalone, G-fileset |
| M3 | #55. A window-free codec target (allocator, compiler, staging arena, texture compressor, texture decoder, JPEG compute, `compress/*`) depending on mango-core and mango-image; `mango-vulkan` links it; `compress/*.hpp` include only what they use | sonnet (same agent) | G-standalone, G-fileset (union unchanged), G-consumer builds the codec target alone |
| R1 | Review, then the three CMake PRs are opened, each naming its issue | fable medium | G-ci |
| M4 | #56. A build option naming the Vulkan header (default `<vulkan/vulkan.h>`); `VK_NO_PROTOTYPES` honored; VMA given its functions explicitly in that configuration | opus | G-standalone, G-consumer with volk, G-encode |
| M5 | #57. `Allocator` constructor adopting a `VmaAllocator`; build option that skips the vendored `VMA_IMPLEMENTATION` | opus (same agent) | G-consumer with its own VMA, G-encode |
| M6 | #58. Fence wait in place of `vkQueueWaitIdle`; optional submit hook in the compressor and decoder configs | opus (same agent) | G-encode with a hook that takes a mutex and counts calls; count equals the number of submits |
| R2 | Review, then the three Vulkan PRs are opened | fable medium | G-ci |
| M7 | Integration branch `erhe` in the fork: `upstream/main` plus every open PR branch. All gates run on it. Its commit is what erhe pins | orchestrator | G-standalone, G-consumer, G-encode |

A PR that upstream changes or declines is reworked on its branch and the
`erhe` branch is rebuilt; erhe keeps pinning the `erhe` branch until
upstream `main` carries everything, then pins upstream.

## Phase E: erhe

| Step | Work | Coder | Gate |
|---|---|---|---|
| E1 | `CPMAddPackage` for `tksuoran/mango` at the M7 commit with the options that build mango-core, mango-image and the codec target only (codec only when `ERHE_GRAPHICS_API_VULKAN`). `src/mango/` and its `add_subdirectory` are removed; `erhe_graphics` and `erhe_imgui` link the mango targets; the Android note in `doc/android.md` and the dependency line in `doc/erhe/graphics.md` are rewritten | sonnet | G-erhe-build; G-erhe-test for the image loader cases; CI for Windows, Linux, Android |
| E2 | `erhe::graphics` gains a block compressor: a backend-neutral class (create info: device; request: source `Texture` level or RGBA8 pixels, target `erhe::dataformat::Format`, effort; result: block bytes) with `is_available()`. The Vulkan implementation owns one `mango::vulkan::Allocator` adopting the device's `VmaAllocator` and one `TextureCompressor` on the device's graphics queue, with the submit hook locking `get_queue_mutex()`. Output is `Blocks`. Other backends report unavailable. `CHANGELOG.md` line | opus | G-erhe-build |
| E3 | Tests in `erhe_graphics_tests`: for BC7, BC5 and ASTC 4x4 (high effort), encode a generated image on the GPU and compare against the source with a PSNR floor - sampled back on the GPU where the device samples the format, decoded on the CPU (astc-encoder) where it does not; an ASTC case with a two channel normal image whose floor a single plane encode misses; the unavailable path on non-Vulkan backends | opus (same agent) | G-erhe-test for the new cases, `ctest -L gpu` filtered to them |
| R3 | Review | fable medium | |
| E4 | Texture graph: an output node compresses its bake on two events: the bake that a scene load triggers, and the explicit compress command (an editor command on the selected `Graph_texture`, and the MCP tool `compress_graph_texture`). Every other bake stays uncompressed. The compress call sits at the bake completion site of the load and in the command. Format and channel layout come from the slot policy function (D2), called with the block family of the running device, which also sets the material's normal map encoding and texture channel indices. The compressed texture replaces the bake through `notify_referenced_texture_changed()`; the next edit bake replaces it with an uncompressed one and restores the material's encoding and channel indices | opus | The compression group added to `scripts/texture_graph_smoke_test.py`: after a load, and after the MCP command, each material slot's texture format is the policy's block format and the rendered image matches the uncompressed reference within a threshold; after an edit the slot is uncompressed again |
| E4q | Graph textures in prepared assets (D5): the export setting with `prepare` and `load`. Under `prepare` the `quest` target writes each graph bake as an ASTC 4x4 Texture item (`ktx2;blocks=astc_4x4`), encoded on the desktop by the compressor in block output with the policy's ASTC column, with the normal map encoding and channel indices of that column in the item's texture properties, and drops the graph textures and bindings; the `pc` target does the same with the BC column. Under `load` the Scene item keeps the graph textures and bindings | opus | A verify group in `scripts/prepared_asset_verify.py` for both values on the `quest` target: under `prepare` the items exist with the ASTC stamp and a copy loaded with ASTC decoded renders within the group's threshold of the source scene; under `load` the loaded copy holds the graph textures bound to their slots |
| E5 | glTF load-time reduction uses the GPU compressor on Vulkan when available, per mip level, in place of the CPU encoders; the encoded texture cache keeps its key. Load time of the Sponza base scene recorded against the CPU figures | opus | `erhe_gltf` reduction test cases; the measurement is in "Measurements" |
| R4 | Review | fable medium | |
| E6 | Documents: `doc/erhe/graphics.md` (the compressor, its threading and limits), `doc/editor/graph_texture.md` (when a bake is compressed), `doc/plans/memory_budget.md` (encoder step), this plan reduced to what remains. Final pass | orchestrator | G-erhe-final |

## Measurements

M0, Apple M4 Pro, `mango_encode_bench` on the 1024 x 1024 gradient,
`Blocks` output from host pixels, mean of 3 runs. First use is the wall
time of the first call (shader compile + pipeline); BC4 and BC5 reuse a
pipeline built earlier, so their first use is not shown.

| Codec | MoltenVK first use / encode (ms) | KosmicKrisp first use / encode (ms) |
|---|---|---|
| BC1 | 50 / 0.29 | 360 / 0.66 |
| BC3 | 49 / 0.39 | 1049 / 0.78 |
| BC4 | - / 0.34 | - / 0.31 |
| BC5 | - / 0.49 | - / 0.50 |
| BC6H | 40 / 0.19 | 200 / 0.49 |
| BC7 | 42 / 0.52 | 246 / 0.57 |
| ETC2 RGB | 44 / 2.57 | 539 / 2.87 |
| ETC2 RGBA | 42 / 0.91 | 529 / 1.18 |
| EAC R11 | 41 / 0.98 | 234 / 0.97 |
| EAC RG11 | 40 / 1.53 | 302 / 1.27 |
| ASTC 4x4 Fast | 45 / 0.23 | 296 / 0.49 |
| ASTC 4x4 High | 93 / 3.08 | 1955 / 4.47 |

The wall time of one 1024 x 1024 call is 0.5 - 1.4 ms above the encode
time. Quality, `mango_encode_quality` on the 1024 x 1024 two channel
normal map, PSNR over RGB against the source: ASTC `High` 68.55 dB,
`Fast` 59.37 dB, CPU astc-encoder 5.3.0 (medium, no normal map flag)
59.66 dB. `High` writes dual plane blocks for 85.9 % of the non void
extent blocks; `Fast` and the CPU encoder write none. Same figures on
both drivers.

E5, Sponza base scene (`res/editor/assets/sponza/base/NewSponza_Main_glTF_003.gltf`,
72 images of 4096 x 4096, all reduced to BC7 under the 3072 MiB budget),
`scripts/scene_load_profile.py` with `open_scene`, windowed Debug
`build_xcode_vulkan` on MoltenVK, M4 Pro, `ERHE_DETERMINISTIC_CLOCK=1`,
`ERHE_DEFAULT_LAYOUT=1`, encoded texture cache and editor asset sidecar
removed before each run: GPU encoder 197.2 s, CPU encoders (compressor
pointer forced null) 601.9 s, open to idle. Both runs include the Debug
PNG decode and CPU mip halving of every image (not split out).

## Decisions

User rulings of 2026-12-06.

- D1 (B7). The header of `compress/block_image.hpp` is taken as an
  accident that upstream fixes in time. No step waits for
  t0rakka/mango#59; phase E lands on `main` like any other work.
- D2 (formats). One function in the editor maps an output slot and the
  device's format support to a block format and a channel layout; E4 and
  nothing else calls it, so a different choice is an edit of that function.
  Its table follows the BC5 packing of the glTF extension draft
  `IDK_BC5_normal_metallicRoughness` (BoyBaykiller/IDKEngine):

  | Slot | BC family | ASTC family (Quest) | Layout, both families |
  |---|---|---|---|
  | Base color, emissive | BC7 sRGB | ASTC 4x4 sRGB | RGB + alpha |
  | Normal | BC5 UNORM | ASTC 4x4 UNORM, dual plane | X in R, Y in G, Z reconstructed (`Normalmap_encoding` two channel RG) |
  | Metallic-roughness | BC5 UNORM | ASTC 4x4 UNORM, dual plane | metallic in R, roughness in G (`material.texture_channels`) |
  | Occlusion | BC4 UNORM | ASTC 4x4 UNORM | R |

  ASTC targets use the high effort encoder, the one with dual plane
  candidates; the two channel sources leave B at zero, so the second plane
  falls on G. An ASTC target whose source has alpha below one is encoded by
  erhe's CPU astc-encoder (`reduce_rgba8_image`) until mango encodes alpha
  (B8). The family is BC where the running device samples BC, else ASTC
  4x4; the `quest` target of the prepared assets always asks for ASTC.

  The standard shader already reads both layouts: the normal map encoding
  selects the two channel RG decode, and the per-material channel indices
  select the metallic, roughness and occlusion channels. For a BC5 or BC4
  target the compressor's source is a two or one channel view of the bake.
- D3 (trigger). A bake is compressed on scene load and on an explicit
  command from the user or from MCP (step E4). Edit bakes stay
  uncompressed.
- D4 (Quest). Quest is the primary target: dual plane ASTC is the
  alternative of the BC formats wherever the plan names a block format
  (goal 4, the ASTC column of D2, step E4q).
- D5 (graph textures in prepared assets; user, 2026-12-06). An export
  setting chooses: `prepare` - each graph bake bound to a material slot
  is encoded at prepare time to the target's block family (ASTC 4x4 for
  `quest`) and written as a Texture item that the slot binds, and the
  prepared assets carry no `Graph_texture` assets or bindings; `load` -
  the prepared assets keep the graph textures and their bindings, and
  the device bakes them and compresses on load (E4). The user left the
  default open; `prepare` is the default, since it keeps encoding off
  the device.

## Later

Not planned here: `CompressOutput::Image` with the image adopted by an erhe
`Texture` (needs B5 and an owning wrap), a destination image and mip level
in `CompressRequest`, a SPIR-V and pipeline cache for the codec shaders
(decided from the M0 first-use numbers), compressing when the graph editor
window closes.

## State

Next step: R4 (reviewer, fable medium), then E6. E5 is done: the
editor owns one `Block_compressor` (`App_context::block_compressor`),
which `reduce_rgba8_image()` uses on the glTF decode workers. Open for
R4 from E5: an OpenXR runtime submits to the graphics queue inside
`xrEndFrame` without erhe's queue mutex (older than this plan; the
compressor's submits from decode workers now overlap XR frames). E4 and E4q are done
(`src/editor/texture_graph/bake_compression.*`, `graph_bake_export.*`;
smoke test section `compression`, 20 checks on MoltenVK;
`prepared_asset_verify.py --only-graph-textures`, 21 checks on headless
Metal and on MoltenVK). E4q added `Gltf_export_arguments::material_override`
in `erhe::gltf`, the channel indices in `ERHE_material` and BC4 in the KTX2
writer; a save writes graph bake slots empty with the uncompressed layout.
Open for R4: the `pc` target under `prepare` (BC7 / BC5 / BC4) has not
run; the GPU ASTC path in the editor has run only in the export (the M4
Pro samples BC, so E4 picks BC); a material whose layout settings come
from a style gets the defaults back on restore; one early E4 run hit a
MoltenVK device loss in an edit-wait loop that later runs did not
repeat; a material name key resolves to the first scene naming it,
closed scenes included (a pre-existing defect the smoke section avoids
with per-run names).
E1, E2, E3 and review R3 are done on branch `worktree-mango` (not pushed):
`erhe::graphics::Block_compressor` with its tests
(`Block_compressor_test.*` in `erhe_graphics_gpu_tests`; 8 pass on
MoltenVK, `unavailable_off_vulkan` runs only off Vulkan and has not run
yet: the Metal headless tree has no GPU test target). The compressor
refuses sRGB texture sources (mango ignores `sourceLinear`), so E4
gives an sRGB slot's bake as host pixels, or bakes it UNORM; its
texture source contract (submitted writes, recording thread) is in
`doc/erhe/graphics.md` "GPU block compressor"; nothing checks it, so
review R4 checks the E4 call site against it. The final pass also
builds `erhe_graphics_gpu_tests` in a non-Vulkan tree (it links
mango-image on every backend). The pin is upstream
`t0rakka/mango` at `6fd95d49` (#67 merged, B9 resolved), with
`LIBRARY_ZLIB`, `LIBRARY_ZSTD`, `LIBRARY_DEFLATE` and `LIBRARY_LCMS2`
OFF; mango then links only erhe's `fmt::fmt`. Windows, Linux and
Android CI of the erhe branch have not run yet (G-erhe-final). Phase M is done: upstream merged #60 - #65 at
`5a5a66e9`. B1 - B6 are resolved upstream, and so is the
`block_image.hpp` header of B7.

- Before the branch reaches `main`, drop the commit that adds
  `memory-bank/local/mango.md` (per-machine notes, committed only on
  this branch; user, 2026-12-06) after moving its content into the
  main clone's `memory-bank/local/context.md`.
- The plan's work runs in erhe worktree `.claude/worktrees/mango`,
  branch `worktree-mango`. A shell `cd` out of that worktree moves the
  session's working directory, after which the worktree guard refuses
  commands; use absolute paths and `git -C` instead of `cd`.
- On macOS mango's lcms2 probe needs `LCMS2_INCLUDE_DIRS` /
  `LCMS2_LIBRARIES` by hand only when `LIBRARY_LCMS2` is ON (top-level
  mango builds); erhe's configure no longer probes it.
- `scripts/configure_xcode_metal_headless.sh` ignores extra arguments,
  unlike the Vulkan wrapper.

- The clone's local branch `erhe-baseline` is upstream `main` plus the
  local `tests/encode` commits (M0 tools, `fileset.py`, the volk, own
  VMA and `--hook` modes of `mango_encode_check`); G-encode builds from
  it.
- The fork holds branches that are no longer needed: the stale first
  pushes `erhe-53-cmake-options`, `erhe-54-explicit-sources`,
  `erhe-55-codec-target`, the merged `pr-*` branches and `erhe`. The
  user gave a standing OK to force-push `erhe` after an upstream change,
  should a later mango change need an integration branch again.
- Commits in the mango clone use the repo-local `user.email` of the
  erhe clone; before it was set, the clone had none and git used a
  host-derived address.
- Vulkan options (#56 - #58): `MANGO_VULKAN_HEADER` (e.g. `<volk.h>`)
  and `MANGO_VULKAN_TARGET` (e.g. `volk`), subproject builds only;
  `MANGO_VMA_IMPLEMENTATION OFF` (static builds only) with
  `Allocator(VmaAllocator, VkDevice)` adopting the application's
  allocator, which compiles against VMA 3.3.0 (erhe's) and 3.4.0;
  `TextureCompressorConfig::submit` takes the queue hook
  (`VkResult(VkQueue, uint32_t, const VkSubmitInfo*, VkFence)`), which
  must submit before it returns. Each encode submits 3 times.
- Codec target: `mango-vulkan-codec`, option `MANGO_BUILD_VULKAN_CODEC`
  (default OFF; `MANGO_BUILD_VULKAN` turns it on). A consumer sets
  `MANGO_BUILD_VULKAN_CODEC ON` and links `mango-vulkan-codec`.
  `compiler.cpp` includes `GlslangToSpv.h` in the installed or the build
  tree layout of glslang (`__has_include`). mango skips
  `find_package(Vulkan)` only when the consumer defines `Vulkan::Vulkan`.
- `tests/consumer` fetches KhronosGroup/glslang 15.1.0; `tests/encode`
  fetches the erhe glslang pin.

- M0 outputs, untracked, in the mango work directory `mango_work/`
  beside the mango fork clone: reference bytes
  `ref_m0/` (MoltenVK) and `ref_m0_kosmickrisp/`; file sets
  `filesets_m0/top_static.json` and `top_shared.json` (identical, 65
  targets, 300 files); build trees `build_encode`, `build_top_static`,
  `build_top_shared`. The block bytes of 3 of the 8 reference files
  differ between the drivers, so G-encode compares against the reference
  of the driver it runs on.
- G-encode: configure `tests/encode` (Ninja, `CMAKE_PREFIX_PATH` of the
  Vulkan SDK and `/opt/homebrew`, `LCMS2_LIBRARIES` /
  `LCMS2_INCLUDE_DIRS` given explicitly where pkg-config is absent;
  mango's configure needs libdeflate and little-cms2 installed), build
  the three tools, run `mango_encode_check --compare <ref>`; KosmicKrisp
  through `VK_DRIVER_FILES`. G-fileset: `tests/encode/fileset.py write
  <build tree> <out.json> --root <mango>`, then `fileset.py compare
  <filesets_m0 json> <out.json>` (empty output, exit 0 passes).
- Every codec compiles and encodes on MoltenVK and on KosmicKrisp.
  mango's compiler needs no SPIR-V optimizer: glslang is fetched with
  `ENABLE_OPT OFF`. The `glslang-config.cmake` redirect works, but only
  with `GLSLANG_ENABLE_INSTALL ON` in the fetched glslang, because
  mango's install export names glslang; M1's optional install rules
  remove that need. `tests/encode` builds the CPU astc-encoder into a
  shared library of its own, since mango-image vendors astcenc and a
  static link of both duplicates symbols.
- The upstream issues t0rakka/mango 53 - 59 are filed and the
  user has ruled on D1 - D4. B8 is filed as t0rakka/mango#69 and B10 as
  #68; neither is part of this plan's work.
- This plan lives on the local branch of the erhe worktree the session
  runs in, not yet on `main`. Phase E commits go on the same branch.
- Per-machine facts (mango fork clone, Vulkan SDK, Ninja) belong in
  `memory-bank/local/context.md` of the main erhe clone under `mango`,
  but are not written there yet: a worktree-isolated session cannot
  write the main clone (the session's auto-memory holds a copy to move
  there). The mango clone sits beside the erhe clone
  (`<your clone>/../mango`, work directory `../mango_work`).
- G-ci: `ci.yml` triggers on pushes and pull requests to `main` /
  `master` and on `workflow_dispatch`; a pushed step branch is run with
  `gh workflow run ci.yml -R tksuoran/mango --ref <branch>`.
- A git command a worktree session runs in the mango clone is a single
  plain `git -C <mango clone> ...`: the session guard refuses command
  substitution, heredocs and chained commands that name another
  repository. Commit messages go through `-F <file>`. The guard also
  refuses a `cd`, a pipe or a redirection in a command that names a path
  in another clone or the mango work directory; run such a program as one
  plain command with absolute paths.
- The mango clone's checkout moves between the step branches; the user
  has been told and has not asked for a separate mango worktree.
- Pull requests to t0rakka/mango are opened at R1 and R2, and the plan is
  the user's standing instruction to open them.
