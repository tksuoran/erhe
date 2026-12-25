# mango as an external dependency, GPU texture compression

Status: in progress

Extends `doc/erhe/graphics.md` ("GPU block compressor", "Image reduction"),
`doc/editor/graph_texture.md` ("Compressed bakes") and
`doc/editor/prepared_assets.md` (the `graph_textures` export setting).

## Built

On `main` since 2026-12-07 (3d6adbb3e). Verification: `ctest -L
"gpu|editor"` on `build_xcode_vulkan` with KosmicKrisp 115 of 115,
`scripts/texture_graph_smoke_test.py` 819 of 819, and every CI build job
and the tests workflow green (Windows, Linux, macOS, Android).

- erhe fetches mango with CPM from the fork `tksuoran/mango` at `14878026`
  (branch `storage-buffer-range`: the ASTC High chunk limit by `maxStorageBufferRange` on
  `astc-high-kernel`, tksuoran/mango#2 on top of #1: upstream
  `6fd95d49` plus the two fixes of "Upstream issues", the block kernels header
  and the ASTC `High` kernel header; then upstream again):
  mango-core, mango-image and, on Vulkan, `mango-vulkan-codec`; the
  vendored `src/mango/` is gone.
- `erhe::graphics::Block_compressor` (every format of the bakes on Vulkan, Metal and
  Metal 4, the CPU encoders elsewhere and for ASTC with alpha, `doc/erhe/graphics.md` "GPU block compressor"), owned by the editor, used by the glTF load-time reduction and the
  texture graph.
- Texture graph bakes compressed by a scene property and on the compress command
  (`texture_graph.compress`, MCP `compress_graph_texture`), formats from
  the slot policy (D2).
- Prepared assets: export setting `graph_textures` (`prepare` / `load`,
  D5).

## Remaining

1. When upstream merges t0rakka/mango#72 and #73 ("Upstream issues"),
   pin erhe to upstream again and drop the fork branch `erhe` from the
   pin.
2. Remove the worktree `.claude/worktrees/mango`, its branch
   `worktree-mango` and the backup branch `local/mango-tested-merge`. The
   per-machine notes of this plan go into the main clone's gitignored
   `memory-bank/local/context.md` (`[MANGO]`).
3. Open points, each unverified or outside this plan's steps:
   - the `pc` target under `graph_textures` `prepare` (BC7 / BC5 / BC4)
     has not run; the verify group covers `quest`;
   - a material whose layout settings come from a style gets the defaults
     back when a compressed bake is dropped;
   - an OpenXR runtime submits to the graphics queue inside `xrEndFrame`
     without erhe's queue mutex (older than this plan; compressor submits
     from load workers can now overlap XR frames);
   - a material name key resolves to the first scene naming it, closed
     scenes included (older than this plan; the smoke test uses per-run
     names).

4. ASTC High on Vulkan (mango `AstcArmCompute::encodeFromImage()`) binds each
   buffer of the plan whole. `getAstcHighPlan()` limits the sum of a chunk's
   buffers to 256 MB and no single one to `maxStorageBufferRange`, so an
   image of 4096 x 4096 binds 215 MB, which a device with the least allowed
   limit of 128 MB refuses. lavapipe is one:
   `Block_compressor_test.astc_4x4_chunks_equal_parts` fails there in CI with
   VUID-VkWriteDescriptorSet-descriptorType-00333. The plan needs the device's
   limit as an input for its chunk size, in the fork's ASTC High header and
   in both of its callers.

## Upstream issues

No step waits for these; erhe works around each.

| Issue | Defect | erhe today |
|---|---|---|
| t0rakka/mango#68 | `CompressRequest::sourceLinear` is never read: an sRGB device source is encoded from linear values | `Block_compressor` refuses sRGB texture sources; callers pass host pixels |
| t0rakka/mango#69 | The ASTC encoders write no alpha | ASTC sources with alpha below one go to the CPU astc-encoder |
| t0rakka/mango#71 (PR #73) | `vulkan/vulkan_api.hpp` includes the consumer's Vulkan header before any header that defines `NOMINMAX`; with `VK_USE_PLATFORM_WIN32_KHR` it pulls in `windows.h`, whose `min` / `max` macros break `std::min` in the codec on MSVC | erhe pins the fork branch `erhe`, which carries the fix |
| t0rakka/mango#70 (PR #72) | `core/string.hpp` defines `FMT_UNICODE 0` on MSVC unconditionally: C4005 when fmt comes first, an error under warnings-as-errors | erhe pins the fork branch `erhe`, which carries the guard |
| t0rakka/mango#59 | `compress/block_image.hpp` says "For internal use only"; the shader license files are absent | Used as is (D1) |

## Measurements

Apple M4 Pro, `mango_encode_bench` (the `tests/encode` tools on the local branch `erhe-baseline` of the mango clone) on the 1024 x 1024 gradient,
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

glTF load-time reduction, Sponza base scene (`res/editor/assets/sponza/base/NewSponza_Main_glTF_003.gltf`,
72 images of 4096 x 4096, all reduced to BC7 under the 3072 MiB budget),
`scripts/scene_load_profile.py` with `open_scene`, windowed Debug
`build_xcode_vulkan` on MoltenVK, M4 Pro, `ERHE_DETERMINISTIC_CLOCK=1`,
`ERHE_DEFAULT_LAYOUT=1`, encoded texture cache and editor asset sidecar
removed before each run: GPU encoder 197.2 s, CPU encoders (compressor
pointer forced null) 601.9 s, open to idle. Both runs include the Debug
PNG decode and CPU mip halving of every image (not split out).

## Decisions

User rulings of 2026-12-06.

- D1 (t0rakka/mango#59). The header of `compress/block_image.hpp` is taken as an
  accident that upstream fixes in time. No step waits for
  that issue; the work lands on `main` like any other work.
- D2 (formats). One function in the editor maps an output slot and the
  device's format support to a block format and a channel layout
  (`get_bake_slot_policy`); every bake encode goes through it, so a
  different choice is an edit of that function.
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
  (t0rakka/mango#69). The family is the scene's choice resolved against what the
  running device samples (`Scene_settings::graph_bake_block_family`, automatic
  is BC where sampled, `doc/editor/graph_texture.md` "Bake format"); the `quest`
  target of the prepared assets always asks for ASTC.

  The standard shader already reads both layouts: the normal map encoding
  selects the two channel RG decode, and the per-material channel indices
  select the metallic, roughness and occlusion channels. For a BC5 or BC4
  target the compressor's source is the bake read back and repacked into
  two or one channels.
- D3 (trigger). A bake is compressed where the scene's bake format is
  `native_compressed` (user, 2026-12-12) and on an explicit command from
  the user or from MCP; a graph shown in a window is uncompressed
  (`doc/editor/graph_texture.md` "Bake format").
- D4 (Quest). Quest is the primary target: dual plane ASTC is the
  alternative of the BC formats wherever a block format is named (the
  ASTC column of D2, the `quest` target).
- D5 (graph textures in prepared assets; user, 2026-12-06). An export
  setting chooses: `prepare` - each graph bake bound to a material slot
  is encoded at prepare time to the target's block family (ASTC 4x4 for
  `quest`) and written as a Texture item that the slot binds, and the
  prepared assets carry no `Graph_texture` assets or bindings; `load` -
  the prepared assets keep the graph textures and their bindings, and
  the device bakes them and compresses on load. The default is
  `load` since a prepared run caches its bakes (user, 2026-12-12:
  a compact download before a fast first start).

## Later

Not planned here: `CompressOutput::Image` with the image adopted by an erhe
`Texture` (needs B5 and an owning wrap), a destination image and mip level
in `CompressRequest`, a SPIR-V and pipeline cache for the codec shaders
(decided from the first-use numbers in "Measurements"), compressing when the graph editor
window closes.
