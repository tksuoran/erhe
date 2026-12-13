# Normal map mip levels: three-channel chain, normalized, then two channels

Status: proposed

The user, 2026-12-13: "We might want Kaiser filter back - we need good quality
filter for normalmaps. Normalmaps should have mipmaps generated in native 3
channel form, normalized, then converted to final 2 channel form. Either put
Kaiser back or find better filter." Extends `doc/editor/graph_texture.md`
"Compressed bakes" and `doc/erhe/graphics.md` "Image reduction".

## The normal path today

1. `Bake_compressor::compress()` (`src/editor/texture_graph/bake_compression.cpp:299`),
   `Graph_bake_store::run_store_task()` (`graph_bake_store.cpp:537`) and the
   export (`src/editor/assets/scene_export.cpp:1536`) call
   `make_bake_layout_pixels()` (`bake_compression.cpp:379`) on the bake's
   RGBA8 UNORM level 0.
2. The normal slot's policy layout is `Bake_channel_layout::rg`
   (`get_bake_slot_policy()`, `bake_compression.cpp:124`), so the function
   writes `(in[R], in[G], 0, 255)` per texel (`:415`); the channels come from
   `get_bake_source_channels()` (`:72`, R and G for the normal slot).
3. `encode_bake()` (`:503`) hands these pixels to
   `erhe::graphics::reduce_rgba8_image()`
   (`src/erhe/graphics/erhe_graphics/image_encoder.cpp:454`), which copies
   them as level 0 and builds every further level from them in
   `Mip_resampler` with `Mip_filter::lanczos` (`get_bake_mip_filtering()`,
   `bake_compression.cpp:359`).
4. Each RGBA8 level goes to the GPU block compressor as it is
   (`encode_level_on_gpu()`, `image_encoder.cpp:397`; BC5 keeps R and G) or
   to the CPU ASTC encoder.

The defect: every level below 0 is a filtered X and a filtered Y with Z
dropped before filtering. A filtered normal is shorter than one, the shader
(`res/shaders/standard.frag:1129`) reconstructs `Z = sqrt(1 - X^2 - Y^2)` from
the shortened X and Y, and the reconstructed normal leans toward +Z: bumps
flatten with distance, by an amount that depends on how much the normals under
a texel disagree. Filtering X and Y alone is the bug; a two-channel level is
correct only when it is the X and Y of a unit vector.

## Where Z comes from

Level 0 of the bake holds X, Y and Z in R, G and B; the graph bakes nothing
new. Evidence: the Material output node bakes a flat normal to
(128, 128, 255) (`doc/editor/texture_graph.md` "Material output";
`scripts/texture_graph_smoke_test.py:2301` asserts it), the normal bake is
RGBA8 UNORM (`get_bake_format()`), and `get_bake_source_channels()` returns R
and G for the normal slot whatever the material's encoding, so the compressed
path already takes X from R and Y from G of a three-channel bake. Z is
discarded only at `bake_compression.cpp:417`. See question 2 for a graph that
bakes two channels.

## The new order

Level 0 XYZ -> normalize -> [filter XYZ -> normalize -> write X and Y] per
level -> block encode. The stages:

- `make_bake_layout_pixels()` stops collapsing the normal slot: it copies R,
  G and B and writes alpha 255. `Bake_layout_pixels::pixels` is then the
  three-channel level 0 for that slot.
- `erhe::graphics::Mip_resampler` normalizes and writes the two-channel
  level, selected by a new `Mip_filtering::content`. The 3 -> 2 conversion
  happens in `Mip_resampler::write_rgba8()`, on the RGBA8 level, before
  `encode_level_on_gpu()` / the ASTC encoder; the block encoders are
  untouched and see `(X, Y, 0, 255)` as they do today.

Why the normalization lives in `erhe::graphics` and not in the editor: it has
to run on the float level inside `Mip_resampler`. An editor-side pass over
`make_rgba8_mip_chain()` output would normalize 8-bit codes of a shortened
vector (the quantization error grows by 1 / length) and would need a second
public entry that encodes prebuilt levels. `erhe::graphics` stays generic: the
new enum describes the data ("RGB is a biased unit vector"), exactly as the
`srgb` flag describes a transfer; which slot is a normal map, and that the
final form is two channels, stays in `get_bake_mip_filtering()`.

```cpp
// What a level's RGB holds (doc/erhe/graphics.md "Image reduction").
enum class Mip_content : unsigned int {
    color = 0,       // independent channels
    unit_vector_xyz, // a unit vector, 0.5 is 0: every level normalized, X Y Z in R G B
    unit_vector_xy   // the same vector written X in R, Y in G, B zero, A one; Z >= 0
};
// Mip_filtering gains: Mip_content content{Mip_content::color};
```

Rules of the unit vector modes (`ERHE_VERIFY(!srgb)` for both):

- Decode and encode match the shader's default
  (`Material::normal_texture_decode_scale` 2, `..._bias` -1): `n = 2 * v - 1`
  on the float value `v = code / 255`, `code = round(255 * (0.5 * n + 0.5))`.
  A flat (128, 128, 255) survives every level as (128, 128).
- The constructor normalizes level 0 in place (stored biased), so every
  source normal weighs the same in the filter.
- `next_level()` is unchanged: it filters the biased values, which equals
  filtering the signed ones since the weights sum to one. `m_level` keeps
  the filtered, shortened vectors; a level is `normalize(filter^n(level 0))`,
  so the normalization does not compound down the chain.
- `write_rgba8()` normalizes each texel in signed space, then encodes. For
  `unit_vector_xy` a texel with `Z < 0` is set to `Z = 0` and X, Y normalized
  again, so the shader's reconstruction equals the written normal.
- A texel shorter than `2 / 255` has no direction at 8 bits (level 0) or its
  normals cancel (a level): it is written as (0, 0, 1), the flat normal.
- Level 0 takes the same write path (`reduce_rgba8_image()` line 478 and
  `make_rgba8_mip_chain()` line 553 copy the source for `color` only), so the
  compressed level 0 is the direction the uncompressed three-channel bake
  shows (`standard.frag:1137` normalizes it). On a unit-length source this
  moves a code by at most 1.
- Handedness needs nothing: the shader flips Y after decoding.

## The filter

Measured on a 1-D 2x reduction with the three kernels as they are scaled here
(numpy; step at an odd texel, the worst phase; "tilt" is the false slope in
the flat texels beside a 45 degree crease after normalization; pass and alias
are gains at 0.5 and 1.25 of the level's Nyquist frequency):

| Filter | Overshoot | Tilt | Pass | Alias |
|---|---|---|---|---|
| box | 0 | 0 | 0.92 | 0.56 |
| lanczos `la` 3 (today) | 8.2 % | 3.2 deg | 1.01 | 0.12 |
| kaiser (basis_universal: support 3, alpha 4.12) | 7.7 % | 3.0 deg | 1.00 | 0.12 |
| lanczos `la` 2 | 5.1 % | 2.0 deg | 0.94 | 0.22 |
| mitchell | 1.9 % | 0.8 deg | 0.84 | 0.17 |

- basis_universal's Kaiser and LANCIR at `la` 3 are the same filter for this
  purpose: a sinc over 3 lobes (6 source texels per axis at 2x) under a
  window; only the window differs (Bessel against sinc), worth 6 % of the
  ringing and nothing in the pass or stop band. Restoring
  `Mip_filter::kaiser` (a revert of `f1aef22c5`) changes no visible result.
- What distinguishes filters here is the lobe count. `la` 2 rings a third
  less and lets twice the aliasing through; aliased normals sparkle under a
  specular highlight, which is worse than a 3 degree halo beside a hard
  crease.
- The [0, 1] clamp after a level touches a normal component only at grazing
  tilts (|X| or |Y| near 1); the normalization that follows absorbs it. The
  clamp does not hide ringing in a normal map - the normalization keeps it as
  tilt - which is why the table reports tilt.

Recommendation: keep `Mip_filter::lanczos` at `la` 3 for the normal slot and
add nothing. The loss the user sees comes from the missing normalization, not
from the window. If the user rules for less ringing after seeing the result,
the parameter is `float lanczos_lobes{3.0f}` on `Mip_filtering` (feeds
`avir::CLancIRParams::la`; `lanczos_margin` 8 covers up to 4), set to 2 in
`get_bake_mip_filtering()` for the normal slot; if the user rules for Kaiser,
revert `f1aef22c5` and name it there (question 1).

## Steps

Each step is one commit, checked with its own command alone
(`AGENTS.md` "When to run the slow test suites"). Build tree here:
`build_ninja_linux_vulkan`.

1. `erhe::graphics`: `Mip_content` and `Mip_filtering::content` in
   `src/erhe/graphics/erhe_graphics/image_encoder.hpp`; in
   `image_encoder.cpp`, `Mip_resampler` gets the constructor normalization
   and the unit vector branch of `write_rgba8()` (one private helper that
   decodes, normalizes and applies the short-vector rule), and
   `reduce_rgba8_image()` / `make_rgba8_mip_chain()` write level 0 through
   the resampler unless the content is `color`. No caller sets the field, so
   no encoded byte changes. `CHANGELOG.md` "Added" line. Tests in
   `src/erhe/graphics/test/test_image_encoder.cpp`, in the style of
   `lanczos_level_matches_a_reference_halving`
   (`make_rgba8_mip_chain()`, wrap edges, both filters in a loop):
   - `unit_vector_levels_of_a_tilted_constant_field_stay_unit_length`: a
     32 x 32 constant normal tilted 30 degrees; every level of the
     `unit_vector_xyz` chain decodes to length 1 within 2 / 255 and to the
     source direction within 1 code.
   - `unit_vector_levels_of_a_varying_field_stay_unit_length`: normals of a
     sine height field; every texel of every level has length 1 within
     2 / 255, where the `color` chain of the same pixels is measurably
     shorter at level 2 (the defect, pinned).
   - `unit_vector_xy_level_is_the_converted_xyz_level`: for every level, the
     `unit_vector_xy` texel equals (R, G, 0, 255) of the `unit_vector_xyz`
     texel.
   - `unit_vector_xy_reconstructs_to_the_xyz_level`:
     `sqrt(1 - X^2 - Y^2)` of an xy level matches the xyz level's Z within
     2 codes (the shader's view).
   - `unit_vector_degenerate_texels_are_flat`: a (128, 128, 128) source and
     a 2 x 2 of cancelling normals write (128, 128, 255); a texel with B
     below 128 writes Z = 0 with X, Y on the unit circle in the xy mode.
   - `unit_vector_flat_field_is_unchanged`: (128, 128, 255) in, (128, 128,
     255) and (128, 128, 0) out at every level.
   Check: `erhe_graphics_tests --gtest_filter=Image_encoder.*`.
2. Editor: in `src/editor/texture_graph/bake_compression.cpp`,
   `get_bake_mip_filtering()` sets `content` to `unit_vector_xy` for
   `Bake_slot::normal`; `make_bake_layout_pixels()` copies R, G, B with alpha
   255 when `out.mip_filtering.content` is not `color` (before the layout
   switch; `source_channels` stay unused for that slot, as R and G are
   today). `c_bake_encode_recipe_version` 3 -> 4
   (`bake_compression.hpp:162`). Comments: `Bake_layout_pixels` ("level 0 as
   the encoder takes it: the policy layout, XYZ for the normal slot"), the
   `get_bake_mip_filtering()` and `encode_bake()` declarations. Checks:
   `editor_texture_graph_tests --gtest_filter=Bake_key.*` and
   `scripts/texture_graph_smoke_test.py --only material_output,bake_key,stored_bakes,bake_format`
   (`editor_texture_graph_tests` does not compile `bake_compression.cpp`, so
   the per-level proof is step 1's and the smoke groups prove that normal
   bakes compress, store and restore under the new recipe).
3. Documents: `doc/erhe/graphics.md` "Image reduction" (`Mip_content`, the
   rules above in present tense); `doc/editor/graph_texture.md` "Compressed
   bakes" (the paragraph at line 296 and the Normal row of the table: "X in
   R, Y in G of the normalized level, B zero"). Check:
   `python3 scripts/check_doc_links.py` (`py -3` on Windows).
4. Only on the user's ruling in question 1: `lanczos_lobes` (or the revert
   of `f1aef22c5`), one more test beside `lanczos_levels_stay_in_range`,
   recipe 4 -> 5, the filter sentence of both documents.
5. Final pass, once: `ctest -j 2 -LE "gpu|editor"`, the full
   `erhe_graphics_tests` and `editor_texture_graph_tests`, the full
   `scripts/texture_graph_smoke_test.py`; `src/example`, `src/hello_swap`
   and `src/hextiles` build. Then delete this plan and its lines in
   `doc/plans/open_items.md` and `doc/README.md`.

On the user's machine, since this container has neither: the Windows / MSVC
build, the Android build, and a look at a compressed normal bake at a
distance on a hardware GPU (the container's Vulkan device is lavapipe, so its
BC5 and ASTC encodes show that the path runs, not how it looks).

## Keys and caches

- `c_bake_encode_recipe_version` 3 -> 4 in step 2 (5 if step 4 happens):
  every compressed store item and Export item of every slot gets a new key
  and is encoded again on its next use; the items of the old recipe stay in
  the store unread.
- `Bake_layout_hash` keeps its definition (the hash of
  `Bake_layout_pixels::pixels`) and its value changes for the normal slot,
  since the pixels now carry Z. That is wanted: the encoded bytes now depend
  on Z. `Bake_layout_hash_cache` lives in memory per node and is keyed by
  the bake serial, so it needs no invalidation.
- `c_bake_key_render_version` (`bake_key.hpp:20`) stays 1: the graph renders
  the same bake.

## Risks

- Level 0 of a normal bake changes by up to one code where the source is
  unit length and by more where it is not (a blend that leaves normals
  short); the compressed bake then matches the uncompressed one better than
  today.
- A normal bake whose B is not Z (question 2) would be written as a rim
  normal.
- The glTF load-time reduction (`src/erhe/gltf/erhe_gltf/gltf_fastgltf.cpp`,
  `Image_reduction`) and the prepared assets' basis_universal mip generation
  (`doc/erhe/graphics.md:1336`) filter normal maps without normalizing them.
  `Mip_filtering::content` is what the first would set; both are outside
  this plan.

## Questions for the user

1. Filter: keep lanczos `la` 3 (recommended, table above), `la` 2 for the
   normal slot, or basis_universal's Kaiser back? Steps 1 - 3 do not depend
   on the answer.
2. Does any graph bound to a normal slot bake two channels (B not Z)? The
   documents describe three-channel bakes only. If one exists, step 2 also
   carries the material's `Normalmap_encoding` to
   `make_bake_layout_pixels()`, which reconstructs Z at level 0 for a
   two-channel source.
