# Lanczos mip levels for texture graph bakes (LANCIR from avaneev/avir)

Status: proposed

The mip levels of the texture graph's compressed and exported bakes move
from basis_universal's kaiser filter to the Lanczos resampler of
`https://github.com/avaneev/avir` (MIT, header-only). This plan names the
resampler, the code it replaces, the dependency, the cache invalidation and
the build steps. Open rulings are in "Rulings needed"; the steps assume the
recommended answer of each.

## Current state

Two paths make the levels of a graph texture:

- **CPU, compressed and exported bakes.** `encode_bake()`
  (`src/editor/texture_graph/bake_compression.cpp:520-545`) calls
  `erhe::graphics::reduce_rgba8_image()` with the slot's
  `get_bake_mip_filtering()` (`bake_compression.cpp:359-367`): wrap on both
  axes; `Mip_filter::kaiser` for base color, emissive and normal;
  `Mip_filter::box` for metallic-roughness and occlusion.
  `Mip_resampler` (`src/erhe/graphics/erhe_graphics/image_encoder.cpp:96-186`)
  holds the level in float (sRGB RGB decoded to linear light, alpha linear),
  halves it with basis_universal contributor lists (`Contributor_list`,
  `image_encoder.cpp:72-92`), clamps to [0, 1] and writes RGBA8.
  `make_rgba8_mip_chain()` (`image_encoder.cpp:459-483`) uses the same class.
- **GPU, render targets and uncompressed bakes.**
  `Blit_command_encoder::generate_mipmaps()` (a 2x2 linear blit per level)
  runs after each render of a mipmapped target
  (`src/editor/texture_graph/texture_renderer.cpp:1011-1015`) and after the
  upload of a stored uncompressed bake (`Texture_renderer::make_bake_target()`,
  `texture_renderer.cpp:1193-1230`, called from `graph_bake_store.cpp:111`).

`Mip_filter::kaiser` has one caller, `get_bake_mip_filtering()`. Every other
`reduce_rgba8_image()` caller (the glTF load reductions) uses the default
`Mip_filter::box`.

Cache keys: `c_bake_key_render_version` (`bake_key.hpp:20`) versions the
rendered level 0; `c_bake_encode_recipe_version`
(`bake_compression.hpp:162`, value 2) versions the encoded chain and is part
of the store key of every compressed item (`make_graph_bake_use_key()`,
`graph_bake_store.cpp:181-193`) and of the Export item
(`src/editor/assets/scene_export.cpp:1570`).

## Resampler: LANCIR

The repository holds two resizers. The plan uses `lancir.h` (`avir::CLancIR`):

- It is one header with no other file; `avir.h` needs its `avir_float4_sse.h`
  / `avir_float8_avx.h` companions for SIMD and designs a multi-stage filter
  bank per resize, which pays off for arbitrary ratios on 8/16-bit images,
  not for a chain of exact halvings.
- It takes and returns `float` (`Tin` and `Tout` both float: unity scale, no
  internal clamp or quantization), so the level stays in float linear light
  between halvings, as `Mip_resampler` keeps it today.
- It has SSE2, AVX, NEON and WASM paths selected by the compiler's defines,
  and a plain C++ path; ElCount 1 to 4 interleaved.
- `CLancIRParams` exposes `kx`, `ky`, `ox`, `oy` (source step and start
  offset) and `la` (the Lanczos `a`, default 3.0). The padding scheme below
  needs `ox` / `oy`.
- A `CLancIR` object is not thread-safe and keeps its buffers between calls:
  one object per `Mip_resampler`, which is per call, so the concurrent glTF
  decode workers share nothing.

## What changes in `erhe::graphics`

- `Mip_filter` gains `lanczos` (LANCIR, `la` 3.0) and loses `kaiser`, which
  has no caller once the bakes switch. `box` stays the default and keeps the
  basis_universal contributor lists (`Contributor_list`, the two loops of
  `Mip_resampler::next_level()`).
- `Mip_edge` keeps `clamp`, `wrap` and `mirror` with their meaning. LANCIR
  itself replicates the edge texel, so for `lanczos`
  `Mip_resampler::next_level()` resizes a padded copy of the level:
  1. `margin` = 8 source texels per side (`la` 3 at step 2 reaches 6; 8
     keeps SIMD-friendly even sizes). The padded level is
     `(width + 2 * margin) x (height + 2 * margin)`; a margin texel is read
     from the level by the axis' `Mip_edge` (index modulo size for `wrap`,
     reflected for `mirror`, nearest edge for `clamp`), so a level smaller
     than the margin wraps several times.
  2. `resizeImage<float, float>()` from the padded level into the
     `dst_width x dst_height` level with `kx = width / dst_width`,
     `ky = height / dst_height`, `ox = oy = margin` (LANCIR adds the
     centering half-step itself for positive `kx`). No crop pass.
  3. Clamp the result to [0, 1], as today (a Lanczos lobe overshoots).
  The padded buffer is the existing `m_scratch` member; the `CLancIR` object
  is a new member, held through a forward-declared pointer or defined in the
  `.cpp` only (see "Dependency").
- sRGB handling is unchanged: the constructor decodes sRGB RGB to linear
  light, `write_rgba8()` encodes it, alpha is linear and filtered straight
  (not premultiplied) as a fourth channel. LANCIR's own sRGB option is not
  used.
- Each level is resampled from the float level above, as today.
- `reduce_rgba8_image()`, `make_rgba8_mip_chain()`, `Image_reduction` and
  `Mip_filtering` keep their signatures.

## Slot policy

`get_bake_mip_filtering()` (`bake_compression.cpp:359`):

| Slot | Filter | Reason |
|---|---|---|
| base color, emissive | `lanczos`, linear light | color detail |
| normal | `lanczos` | the bake is two-component RG (BC5, `Texture_normal_encoding::two_component_rg`); the shader reconstructs Z, so a level needs no renormalization |
| metallic-roughness, occlusion | `box` | packed data; a negative lobe shifts values near 0 and 1 |

Edges stay `wrap` on both axes for every slot. Base color alpha is filtered
straight, so a texel with alpha 0 contributes its RGB to its neighbours
exactly as with kaiser today.

## GPU path: unchanged

The render targets and the uncompressed bakes keep
`Blit_command_encoder::generate_mipmaps()`:

- A mipmapped target is regenerated after every render of a `buffer`,
  `iterate` or output node, including every frame of a parameter drag. A
  CPU chain there is a readback with `submit_command_buffer_and_wait()`, the
  resample and an upload per render (16 MB each way for one 2048 x 2048
  RGBA8 target), on the main thread.
- The targets include `f16` / `f32` formats; the CPU resampler is RGBA8.
- The stored uncompressed bake holds level 0 only and must show the same
  levels after a load as after a render (`doc/editor/graph_texture.md`
  "Stored bakes"), so `make_bake_target()` follows the render path.
- What ships and what a device with block compression samples is the
  compressed chain, which is the one this plan changes.

The visible consequence, which exists today between box and kaiser: an
uncompressed bake (compression off, or a format the encoder does not take)
shows GPU box levels while its compressed version shows Lanczos levels.

## Cache invalidation

`c_bake_encode_recipe_version` goes from 2 to 3 in the commit that changes
`get_bake_mip_filtering()`. Every compressed store item and Export item gets
a new key; the old items are unreferenced and the store's existing cleanup
removes them. `c_bake_key_render_version` stays 1: level 0 and the GPU
levels are the same pixels. `Bake_key_builder::add_target()`
(`bake_key.cpp:44`) keeps hashing `options.mipmap` as is. The glTF
`image_reduction_cache` is unaffected: its reductions use `box`.

## Dependency

Root `CMakeLists.txt`, beside the `basis_universal` and `astcenc` blocks
(about line 1005 - 1030), with a comment naming the license (MIT) and that
`lancir.h` is included by `erhe::graphics` only:

```cmake
CPMAddPackage(
    NAME              avir
    GIT_TAG           3.1
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY avaneev/avir
    DOWNLOAD_ONLY     YES
)
```

- No fork: the header is used unmodified. A compile fix found during step 1
  (NDK, clang-cl, MSVC `/W4 /WX`) goes upstream first and into a
  `tksuoran/avir` fork branch only if upstream cannot take it in time
  (`doc/cmake_conventions.md`, fork rules).
- `src/erhe/graphics/CMakeLists.txt`: add
  `target_include_directories(${_interface_target} SYSTEM PRIVATE "${avir_SOURCE_DIR}")`
  next to the `basis_universal` one (line 248). `SYSTEM` keeps the header's
  warnings out of the erhe warning set; `PRIVATE` keeps it out of every
  consumer.
- `#include <lancir.h>` appears in exactly one file,
  `erhe_graphics/image_encoder.cpp`, after the erhe includes. It is not
  added to the PCH and no header of `erhe::graphics` names an `avir::` type.
- `doc/erhe/graphics.md` "Dependencies" (line 1430) gains avir in the
  External list.

## Steps

Each step is one commit. Build with the platform's wrapper tree
(`doc/agents/linux.md`, `windows.md`, `macos.md`); run only the named filter.

1. **Dependency.** Add the `CPMAddPackage` block and the include directory
   as above; no source includes the header yet. Verify: configure with the
   platform wrapper and confirm `.cpm_cache` holds `avir/.../lancir.h`, then
   `cmake --build <tree> --target erhe_graphics_tests`.
2. **`Mip_filter::lanczos`.** `image_encoder.hpp:22-26`: add `lanczos` with a
   one-line comment. `image_encoder.cpp`: `get_resample_filter()` (line 65)
   stays for `box` / `kaiser`; add `#include <lancir.h>`; `Mip_resampler` gains the `CLancIR` member and
   `next_level()` (lines 117-161) branches on `m_filtering.filter` into a new
   private `next_level_lanczos()` implementing "What changes" 1 - 3, with a
   private `fill_padded()` that writes `m_scratch` from `m_level` by
   `Mip_edge`. Tests, `src/erhe/graphics/test/test_image_encoder.cpp`: add
   `lanczos` to the filter loops of
   `wrapped_levels_follow_a_shift_of_a_tiling_image` (line 126; the
   wrap-differs-from-clamp branch at line 142 covers `lanczos` too) and
   `mip_chain_keeps_a_constant_image_and_halves_odd_sizes` (line 153); add
   `lanczos_level_matches_a_reference_halving` (a 16 x 16 one-channel
   pattern against weights computed in the test from `sinc(x) * sinc(x / 3)`
   at step 2 with wrap, tolerance 1 / 255) and
   `lanczos_levels_stay_in_range` (a 0 / 255 checkerboard and a step edge,
   every level within [0, 255] and the step's far sides exact).
   `CHANGELOG.md` "Added": the `lanczos` value.
   Verify: `erhe_graphics_tests --gtest_filter=Image_encoder.*`.
3. **Bakes switch.** `bake_compression.cpp:359-367`: `kaiser` becomes
   `lanczos`. `bake_compression.hpp:162`: `c_bake_encode_recipe_version` 3.
   Update the comment at `bake_compression.hpp:88` if it names the filter.
   Verify: `editor_texture_graph_tests --gtest_filter=Bake_key.*` (the key
   tests that include the recipe), then one headless run of
   `scripts/texture_graph_smoke_test.py --only-material` (bake, compress,
   bind) and a look at a `render_scene_image` of a tiling material at a
   grazing angle: no seam at the tile edge.
4. **Remove `kaiser`.** `image_encoder.hpp`: drop the enum value.
   `image_encoder.cpp`: `get_resample_filter()` returns the box filter only
   and loses its parameter; `Contributor_list` loses its `filter` argument.
   `test_image_encoder.cpp`: replace `kaiser` by `lanczos` at lines 132, 142
   and 161. `CHANGELOG.md` "Removed": `Mip_filter::kaiser`.
   Verify: `erhe_graphics_tests --gtest_filter=Image_encoder.*`; build
   `editor`, `example`, `hello_swap`, `hextiles`.
5. **Documents.** `doc/erhe/graphics.md` "Image reduction" (lines
   1403 - 1412): the two filters, the padded Lanczos resize and its edge
   modes; "Dependencies" (line 1430). `doc/editor/graph_texture.md`
   "Compressed bakes" (lines 302 - 307): lanczos for base color, emissive and
   normal. `doc/editor/texture_graph.md` (lines 844 - 852) and
   `doc/editor/graph_texture.md` "Stored bakes" (line 202) already state the
   GPU path correctly and stay. Remove this plan's line from
   `doc/plans/open_items.md` "Work order" in this commit, and set this
   file's `Status:` to done. Verify: `py -3 scripts/check_doc_links.py`.

Final completion pass (once, after step 5): `ctest -j <half the hardware
threads> -LE "gpu|editor"`, `erhe_graphics_gpu_tests
--gtest_filter=Block_compressor_test.reduction_*`,
`scripts/texture_graph_smoke_test.py` in full, and a build of the Windows
(MSVC and clang-cl) and Android trees for the header's SIMD paths.

## Rulings needed

1. **LANCIR or full AVIR.** The plan uses `lancir.h` from the avir
   repository (reasons in "Resampler"). Full `avir.h` gives a steeper
   low-pass per level at several times the CPU cost and with more code in
   the build.
2. **GPU path.** Recommended: unchanged, for the reasons in "GPU path". The
   alternative that keeps renders fast - CPU Lanczos levels only for a
   settled uncompressed bake (after the store write, and on install) - makes
   the levels change a moment after an edit ends and needs the uncompressed
   store item to carry its chain.
3. **Normal slot.** Lanczos as recommended, or box: overshoot on RG moves a
   steep normal past unit length before the [0, 1] clamp.
4. **Alpha.** Straight alpha as today, or premultiplied filtering for base
   color (removes dark or bright fringes where alpha reaches 0; changes the
   levels of every base color with alpha).
5. **glTF load reductions.** They stay `box` in this plan. Moving color
   textures to `lanczos` changes the `image_reduction_cache` key and load
   time; a separate decision.
6. **`la`.** 3.0 (LANCIR's default) or 2.0 (softer, less ringing, cheaper).

## Risks

- `ox` / `oy` semantics with a positive `kx`: the plan relies on LANCIR
  adding the centering half-step to a caller's offset. The shift test of
  step 2 fails on a half-texel error; if it does, pass negative `kx` / `ky`
  and the full offset `margin + (k - 1) / 2`.
- Odd sizes use a fractional step (`width / dst_width`); the bake sizes are
  powers of two, so only `make_rgba8_mip_chain()` callers and tests reach
  it.
- Bit-exactness across CPUs: the SSE2, AVX and NEON paths can differ in the
  last bit. The store key does not depend on the encoded bytes and the two
  block encoders already differ (`doc/erhe/graphics.md` "Image reduction"),
  so a cached item stays valid; tests compare with a tolerance.
- Memory: the padded float copy of a 4096 x 4096 level is about 270 MB, the
  size `m_scratch` reaches today for the horizontal pass at half that; the
  encode runs on a background task.
