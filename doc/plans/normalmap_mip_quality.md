# Bake mip levels: normalized normal maps, filter chosen on the output node

Status: proposed

The user, 2026-12-13: "Normalmaps should have mipmaps generated in native 3
channel form, normalized, then converted to final 2 channel form." and: "Let
user choose filter and settings for it in texture graph output node, you
choose defaults. See what filtering we could do to normalmaps to reduce
aliasing - lean or something - also add control settings for filtering to
graph output node." Extends `doc/editor/graph_texture.md` "Compressed bakes"
and `doc/erhe/graphics.md` "Image reduction".

## The defect

`make_bake_layout_pixels()` (`src/editor/texture_graph/bake_compression.cpp:379`)
writes the normal slot's level 0 as `(in[R], in[G], 0, 255)`, and
`encode_bake()` builds every further level from that in `Mip_resampler`
(`src/erhe/graphics/erhe_graphics/image_encoder.cpp:120`): a filtered X and
a filtered Y, Z dropped before filtering. The shader
(`res/shaders/standard.frag:1129`) reconstructs `Z = sqrt(1 - X^2 - Y^2)` from
the shortened X and Y, so the normal leans toward +Z and bumps flatten with
distance. A two-channel level is correct only as the X and Y of a unit vector.

Level 0 of the bake holds X, Y and Z in R, G and B (the normal pin and
`material_normal_convert` are rgb; a flat normal bakes to (128, 128, 255),
`scripts/texture_graph_smoke_test.py:2301`): the graph bakes nothing new.

## The new order

Level 0 XYZ -> normalize -> [filter XYZ -> normalize -> write X and Y] per
level -> block encode. `make_bake_layout_pixels()` copies R, G, B and writes
alpha 255 for the normal slot. `Mip_resampler` normalizes on the float level
and `write_rgba8()` does the 3 -> 2 conversion, selected by
`Mip_filtering::content`; the block encoders see `(X, Y, 0, 255)` as today.
It lives in `erhe::graphics` because an editor pass over 8-bit levels would
normalize quantized, shortened vectors; the enum describes the data, as the
`srgb` flag describes a transfer.

```cpp
enum class Mip_content : unsigned int {
    color = 0,       // independent channels
    unit_vector_xyz, // a unit vector, 0.5 is 0: every level normalized, X Y Z in R G B
    unit_vector_xy   // the same vector written X in R, Y in G, B zero, A one; Z >= 0
};
```

Rules of the unit vector modes (`ERHE_VERIFY(!srgb)`):

- `n = 2 * v - 1` on `v = code / 255`, the shader's default decode. A flat
  (128, 128, 255) survives as (128, 128).
- The constructor normalizes level 0 in place. `next_level()` filters as for
  color; `m_level` keeps the filtered, shortened vectors, so a level is
  `normalize(filter^n(level 0))` and the normalization does not compound.
- `write_rgba8()` normalizes each texel, then encodes; level 0 takes the
  same path (a code moves by at most 1 on a unit-length source). The xy mode
  sets a `Z < 0` texel to `Z = 0` and normalizes X, Y again. A texel shorter
  than `2 / 255` is written as the flat normal.

## Filters

`Mip_filter` becomes `{ box, lanczos, kaiser, mitchell }` and `Mip_filtering`
gains `float lobes{3.0f}` and `float kaiser_alpha{4.0f}` beside `content`.

- `lanczos` stays LANCIR; `lobes` feeds `avir::CLancIRParams::la` (2 to 4;
  `lanczos_margin` 8 covers 4 at a 2x reduction).
- `kaiser` and `mitchell` take a new separable path, `next_level_kernel()`:
  per axis and destination texel, weights of the kernel stretched by the
  reduction factor, normalized to sum one, sources through `edge_index()`,
  in scratch the resampler keeps. Kaiser:
  `sinc(x) * I0(alpha * sqrt(1 - (x / lobes)^2)) / I0(alpha)`, `|x| < lobes`.
  Mitchell: B = C = 1/3, support 2, no parameter.

A 1-D kernel model of a 2x reduction (numpy, not a run of the erhe
resampler; "tilt" is the false slope beside a 45 degree crease after
normalization; pass and alias are gains at 0.5 and 1.25 of Nyquist):

| Filter | Overshoot | Tilt | Pass | Alias |
|---|---|---|---|---|
| box | 0 | 0 | 0.92 | 0.56 |
| lanczos, 3 lobes | 8.2 % | 3.2 deg | 1.01 | 0.12 |
| kaiser, 3 lobes, alpha 4.12 | 7.7 % | 3.0 deg | 1.00 | 0.12 |
| lanczos, 2 lobes | 5.1 % | 2.0 deg | 0.94 | 0.22 |
| mitchell | 1.9 % | 0.8 deg | 0.84 | 0.17 |

The lobe count decides the result, the window barely does. Fewer lobes ring
less and alias more; aliased normals sparkle under a highlight.

## Output node settings

One value class as a member of both output nodes (both compress bakes; they
share no base below `Texture_graph_node`), its rows and JSON in free functions.

```cpp
enum class Bake_filter_class : unsigned int { color = 0, normal, data }; // of a Bake_slot
class Bake_mip_choice  { public: erhe::graphics::Mip_filter filter; float lobes{3.0f}; float kaiser_alpha{4.0f}; };
class Bake_mip_settings { public: std::array<Bake_mip_choice, 3> choices; }; // by Bake_filter_class
```

The settings are per node and per class, not per slot: `metallic_roughness`
and `occlusion` are one texture (`c_orm_bake`), and base color and emissive
have no reason to differ. Defaults (mine; overrule freely):

| Class | Slots | Filter | Why |
|---|---|---|---|
| color | base color, emissive | lanczos, 3 lobes | today's bytes; the sharpest levels, ringing clamped |
| normal | normal | lanczos, 3 lobes | lowest alias gain of the set; 3 deg of tilt only beside hard creases |
| data | ORM, occlusion | box | packed channels never over- or undershoot; today's choice |

| Setting | Type, range | Default | Widget | JSON (`"mip_filter": {"color": {...}, "normal": ..., "data": ...}`) |
|---|---|---|---|---|
| filter | `Mip_filter` | table above | `imgui_enum_combo` "Color mips" / "Normal mips" / "Data mips" | `"filter"`: `"box"`, `"lanczos"`, `"kaiser"`, `"mitchell"` |
| lobes | float, 2 to 4, rounded to 0.01 | 3: today's value; 4 rings more for little less alias | `ImGui::SliderFloat` row, shown for lanczos and kaiser | `"lobes"` |
| kaiser alpha | float, 2 to 8, rounded to 0.01 | 4: near basis_universal's 4.12; higher is softer | slider row, shown for kaiser | `"kaiser_alpha"` |

- Rows are `graph_parameter_row()` rows at the end of `imgui()`. The
  Material output node shows the three classes; the Output node shows the
  classes of the slots bound to its `Graph_texture` (`Bound_slots`), since
  its one bake is encoded once per bound slot.
- `read_parameters()` takes each key that is present, clamps and rounds; a
  file without the object keeps the defaults.
- The edge mode is not exposed: `Mip_edge` has to equal the address mode the
  bake is sampled with (repeat, bakes tile). It is a fact, not a preference;
  `content` follows the slot for the same reason.
- The settings act where `encode_bake()` runs: compressed bakes and Export.
  An uncompressed bake keeps the levels its render target generates.
- Undo: the node's widgets call `mark_dirty()` with no undo entry and the
  new rows do the same; `texture_graph_set_parameter` carries the new keys
  through `read_parameters()` like every parameter. `texture_graph_properties`
  registers descriptor nodes only.

## From an edit to a rebake

The widget is the change site: the combo when it returns true, a slider at
`ImGui::IsItemDeactivatedAfterEdit()` (one encode per drag). It calls
`leave_compression(); mark_dirty();`, as the Material combo does;
`read_parameters()` calls `leave_compression()` when the settings differ.
The render keys are unchanged, so the bake comes from the store, and the
compression pass (`texture_graph_baker.cpp:758`) encodes under the new block
key or reads the item of a choice encoded before. The user sees the new
levels right after the edit, never a stale bake.

The key carries the choice, since two nodes of one scene can differ:

- `Bake_use` (`node_bake.hpp:61`) gains `Bake_mip_choice mip` with
  `operator==`; `collect_bakes()` fills it from the node's settings.
  `Bake_compressor::compress()`, `Stored_blocks_lookup` and
  `make_bake_layout_pixels()` take the `Bake_use` in place of slot and
  channels; `get_bake_mip_filtering(slot, choice)` builds the `Mip_filtering`.
- `Graph_bake_block_key_inputs` (`src/editor/assets/item_keys.hpp:158`) and,
  for Export, `Texture_key_inputs` gain `mip_filter` (text), `mip_lobes` and
  `mip_kaiser_alpha` (the float bits), written by one `make_bake_mip_key()`
  that zeroes a parameter the filter does not read, so box at 2 and at 3
  lobes share an item.
- The render key (`Bake_key_hasher`, `Bake_key_builder`) and
  `Bake_layout_hash` do not change: no filter changes what they hash.

## Normal map aliasing beyond resampling

A normalized level keeps the mean direction and loses the spread of the
normals under the texel; a smooth highlight on that mean sparkles. Present
today: `ERHE_SPECULAR_ANTI_ALIASING` (`res/shaders/erhe_bxdf.glsl:59`,
`standard.frag:1183`) widens the anisotropic BRDF by a kernel roughness from
screen-space derivatives. It sees the change between pixels, not the spread
a mip level averaged away.

- Toksvig: stores nothing; the shader reads the length of the filtered,
  unnormalized normal and lowers the specular power by it. Needs three
  channel, unnormalized levels at run time, which BC5 and this plan exclude.
- LEAN: stores the mean slope and its second moments (5 values, 16 bits
  wanted, two textures); the shader rebuilds a 2x2 covariance and evaluates
  an anisotropic lobe, correct under any hardware filtering. Needs a second
  texture and sampler per material and a slope-space normal path: too heavy.
- CLEAN: LEAN with one isotropic moment (3 values). The BC5 normal has no
  third channel and ORM uses R, G and B, so it also needs a texture.
- Normal variance into roughness (vMF; what Frostbite and Unreal ship as
  baked specular anti-aliasing): stores nothing new and the shader does
  nothing. At encode time each roughness level texel is widened by the
  spread of the level 0 normals under it: `r = |mean n|`,
  `kappa = (3r - r^3) / (1 - r^2)`, `alpha' = sqrt(alpha^2 + 1 / kappa)`.

Recommendation: normal variance into roughness, as a follow-up plan; nothing
of it in this one. It fits the formats and the shader as they are and adds
to the screen-space kernel. Its cost is in the bake pipeline: roughness is G
of the shared ORM bake, whose chain `encode_bake()` builds on its own (per
slot, in `reduce_rgba8_image()`). The ORM encode then needs the normal bake's
level 0 as a second input, its block key must hash the normal bake key and
the node's normal scale, the ORM bake must exist whenever the normal pin is
linked, and `r` needs a box chain of the normals (negative Lanczos weights
make the length meaningless). Only the Material output node owns both bakes;
its setting there is a strength float, 0 (off) to 2, default 1.

## Steps

Each step is one commit, checked with its own command alone (`AGENTS.md`
"When to run the slow test suites"). Build tree: `build_ninja_linux_vulkan`.

1. `erhe::graphics`: `Mip_content`, `Mip_filtering::content`, the constructor
   normalization and the unit vector branch of `write_rgba8()`; level 0
   through the resampler unless `color`. `CHANGELOG.md`. Tests in
   `src/erhe/graphics/test/test_image_encoder.cpp`: a tilted constant field
   and a sine height field stay unit length within 2 / 255 at every level,
   where the `color` chain of the same pixels is shorter at level 2; the xy
   level is (R, G, 0, 255) of the xyz level and reconstructs its Z within 2
   codes; grey, cancelling and flat sources write the flat normal.
   Check: `erhe_graphics_tests --gtest_filter=Image_encoder.*`.
2. `erhe::graphics`: `Mip_filter::kaiser` and `mitchell`, `lobes`,
   `kaiser_alpha`, `next_level_kernel()`; LANCIR reads `lobes`.
   `CHANGELOG.md`. Tests, every filter in a loop: levels stay in range, a
   constant image is unchanged, a wrapped level of a tiling image tiles;
   kaiser at 3 lobes is within 2 codes of lanczos at 3 on a smooth image;
   lobes 2 and 3 differ. Check: as step 1.
3. Editor: `get_bake_mip_filtering()` sets `unit_vector_xy` for
   `Bake_slot::normal`; `make_bake_layout_pixels()` copies R, G, B, alpha
   255 for it; `c_bake_encode_recipe_version` 3 -> 4. Check:
   `scripts/texture_graph_smoke_test.py --only material_output,bake_key,stored_bakes,bake_format`.
4. Editor: `Bake_filter_class`, `Bake_mip_choice`, `Bake_mip_settings`,
   `Bake_use::mip`, the `Bake_use` signatures, `make_bake_mip_key()` in both
   keys; the nodes hold default settings, no UI. `Item_keys.graph_bake`
   gains: keys differ by filter, by lobes for lanczos, not by lobes for box.
   Checks: `editor_asset_tests --gtest_filter=Item_keys.*`,
   `editor_texture_graph_tests --gtest_filter=Bake_key.*`.
5. Editor: the rows, serialization and change path on both output nodes.
   Smoke test: `section_material_output` sets `mip_filter` through
   `texture_graph_set_parameter`, reads it back and undoes it;
   `section_compression` checks, beside its `scene` parameter check (line
   4247), that the object survives save and load and that a changed normal
   filter gives the compressed normal texture other level 1 bytes.
   Check: the step 3 command with `,compression` added.
6. Documents: `doc/erhe/graphics.md` "Image reduction" (content, filters,
   parameters); `doc/editor/graph_texture.md` "Compressed bakes" (normal row,
   the settings, the block key); `doc/editor/texture_graph.md` "Material
   output" and the Output node (the rows). Check:
   `python3 scripts/check_doc_links.py` (`py -3` on Windows).
7. Final pass, once: `ctest -j 2 -LE "gpu|editor"`, the full
   `erhe_graphics_tests`, `editor_asset_tests`, `editor_texture_graph_tests`
   and `scripts/texture_graph_smoke_test.py`; `src/example`,
   `src/hello_swap` and `src/hextiles` build. Then delete this plan and its
   lines in `doc/plans/open_items.md` and `doc/README.md`.

On the user's machine: the Windows / MSVC and Android builds, and the look
of each filter on a compressed normal bake at a distance on a hardware GPU
(this container's Vulkan is lavapipe, about 190 ms per frame).

## Keys, caches and risks

- Recipe 3 -> 4 and the new key settings: every compressed store item and
  Export item gets a new key and is encoded again on its next use; old items
  stay in the store unread. `c_bake_key_render_version` stays 1. The normal
  slot's `Bake_layout_hash` changes value (the pixels now carry Z); its
  cache is in memory, keyed by the bake serial.
- Each committed setting leaves one block item per slot in the scene's
  container; committing sliders on release and rounding to 0.01 bound that.
- Level 0 of a normal bake moves by more than one code where a blend left
  the normals short.
- `next_level_kernel()` is scalar and slower than LANCIR; step 2 reports
  the time of a 2048 chain.
- The glTF load-time reduction and the prepared assets' basis_universal
  levels filter normal maps without normalizing; `Mip_filtering::content` is
  what the first would set. Both are outside this plan.

## Questions for the user

1. Does any graph bound to a normal slot bake two channels (B not Z)? If one
   exists, step 3 also carries the material's `Normalmap_encoding` to
   `make_bake_layout_pixels()`, which reconstructs Z at level 0; without that
   such a bake is written as a rim normal.
2. Normal variance into roughness: a follow-up plan (recommended, it changes
   what the ORM bake depends on) or further steps of this one?
