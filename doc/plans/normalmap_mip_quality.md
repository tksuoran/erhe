# Bake mip levels: normalized normal maps, chosen filters, normal variance into roughness

Status: in progress

Steps 1 - 8 are built (2026-12-13); R3 and steps 9 and 10 remain. R1 and R2 are done.
The filters' tests pass on Linux Vulkan (lavapipe) and on macOS arm64
(LANCIR's NEON path, MoltenVK): the Windows and Android builds and a visual
check of each filter on real hardware are not done.

The user, 2026-12-13: "Normalmaps should have mipmaps generated in native 3
channel form, normalized, then converted to final 2 channel form." and: "Let
user choose filter and settings for it in texture graph output node, you
choose defaults. See what filtering we could do to normalmaps to reduce
aliasing - lean or something - also add control settings for filtering to
graph output node." Extends `doc/editor/graph_texture.md` "Compressed bakes"
and `doc/erhe/graphics.md` "Image reduction".

Rulings of the user, 2026-12-13: a normal slot bake is three-channel
("Assume now, report error if we run into that"); normal variance into
roughness is part of this plan ("Include in this plan"); Kaiser and Mitchell
are both offered ("include both"). A refused slot reports and the work goes
on: "Refused normal slot should report error, and processing should do what
it can, either skipping or ignoring problem once error is reported" - so
Export logs the error, skips that slot and finishes the rest, as the
compressor and the store task already do; the `can_encode_bake()` gate, a
backend limit on every slot, keeps failing the export. The store task reads a
refused normal bake back and checks it again at every save, with its log
line: "this is desired behavior" (the user, 2026-12-13). Tests render small:
"Use lower texture resolution like 256 for tests".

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

### A bake that is not XYZ

`make_bake_layout_pixels()` is where every caller (`Bake_compressor::compress()`,
`Graph_bake_store::run_store_task()`, the export) first reads the XYZ level
0, so the check sits there, for the normal slot; the function returns false
with an error text where it returns nothing today.

- The pixels are the only signal. A texel fails when its decoded `Z` is
  below `-2 / 255` (B under 126: a tangent-space normal has `Z >= 0`) or its
  length is above `1 + 4 / 255` (an average of unit vectors is never longer
  than one; a short one is a legitimate blend). The slot fails when more
  than 1 % of the texels fail; fewer are stray texels and take the rules
  above. This catches B = 0 and B = 1 with tilted X, Y. It misses a B that
  stays in [0.5, 1] with a total length under one (a height in B over small
  tilts): that bake is filtered as XYZ and comes out too flat.
- A failed slot is not compressed: the material keeps sampling the
  uncompressed bake, as where `encode_bake()` fails (`bake_compression.cpp:305`).
  The two-channel filtering is not kept as a fallback: it is the defect, and
  a second path would hide a graph this plan does not support.
- Report: `log_textures->error("Texture graph compression: '{}' is not a
  three-channel normal bake ({} % of texels): the normal slot stays
  uncompressed")`, and a `Refused_bake{slot, texture_name, reason}` in
  `Bake_compression_report::refused`. The node keeps the reason with the
  bake serial: `imgui()` shows it as a line under the node's rows, and
  `compress()` skips a slot refused for the current serial, so one bake
  reports once. The store task writes no block item for the use; Export
  logs through `log_export`, skips the slot and finishes the rest of the
  export (the user's ruling above), leaving the material on its
  uncompressed bake.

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
have no reason to differ. Defaults:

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
| normal to roughness | float, 0 (off) to 2, rounded to 0.01 | 1: the derived amount | slider row "Normal to roughness", Material output node only | `"normal_variance_roughness"`, beside `"mip_filter"` |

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
  nothing; each roughness level texel is widened at encode time. Chosen.

## Normal variance into roughness

Roughness is G of the ORM bake (`c_orm_bake`), a different bake from the
normal one, and `encode_bake()` builds each slot's chain on its own. The
`metallic_roughness` encode therefore takes the normal bake's level 0 as a
second input.

Per texel of an ORM level below 0, with `g` the filtered roughness texel:

```
r      = length(box average of the level 0 normals under the texel)
kappa  = (3r - r^3) / (1 - r^2)            // nothing added at r = 1
alpha  = (factor * g)^2                    // erhe_bxdf.glsl:220, standard.frag:1086
alpha' = min(1, sqrt(alpha^2 + strength / kappa))
g'     = min(1, sqrt(alpha') / factor)     // g' = g when factor is 0
```

- The level 0 normals are decoded, X and Y multiplied by the node's normal
  scale and normalized, as the shader does. `factor` is the node's
  roughness factor, which the shader multiplies the texel by; it is 1 for
  the ORM bake of unlinked channels.
- `r` comes from a second chain: a box `Mip_resampler` over those normals,
  stepped with the ORM chain, its shortened `m_level` read as the mean. It
  is built only for this, whatever the normal slot's filter: negative
  Lanczos weights make a length meaningless. Cost: one more float RGBA
  chain per ORM encode (67 MB at 2048 for level 0) and its box halvings.
- The widening is applied in `write_rgba8()`, to the written level only, so
  it does not compound; level 0 has `r = 1` and keeps its bytes. `g'` is at
  least `g` and at most 1.

`erhe::graphics` stays generic (`Image_reduction::roughness_widening`, and
a defaulted last parameter of `make_rgba8_mip_chain()`):

```cpp
// Widens one channel by the spread of unit vectors (doc/erhe/graphics.md "Image reduction").
class Mip_roughness_widening
{
public:
    std::span<const std::uint8_t> unit_vectors;          // RGBA8 level 0 of the image's size, biased XYZ; empty for none
    float                         vector_xy_scale {1.0f};
    int                           channel         {1};   // of the image
    float                         roughness_factor{1.0f};
    float                         strength        {1.0f};
};
```

In the editor:

- `Bake_use` gains `Bake_variance_use variance` (the normal bake's key, the
  normal scale, the roughness factor, the strength), filled by
  `collect_bakes()` for `Bake_slot::metallic_roughness` when the normal pin
  is linked and the strength is above 0; `channel` is the layout channel
  that holds roughness. The `occlusion` use of the same bake has none.
- `Bake_layout_pixels` gains the normal level 0 and the three floats; the
  three callers of `make_bake_layout_pixels()` read the normal bake of the
  same node and bake serial (the compressor a second readback, the store
  task a second image captured with the task). The two-channel check above
  covers these pixels too: a failed normal bake leaves ORM unwidened and is
  reported once.
- Keys: `make_graph_bake_block_key()` adds `variance_normal` (the normal
  bake key), `variance_normal_scale`, `variance_roughness` and
  `variance_strength` (float bits), only when the use has a variance, so an
  unwidened ORM keeps its key. `Bake_layout_hash` covers the same four for
  the Export key.
- With the normal pin linked and the strength above 0, `compose_orm()`
  composes the ORM bake even when occlusion, roughness and metallic are all
  unlinked, and the node binds it to the metallic-roughness slot. It holds
  (1, 0.5, 1), with material roughness 1 and metallic 0: the 0.5 and 0 the
  node gives a material without an ORM bake, so level 0 keeps its look. A
  texel of 1 has no room to widen, since `g'` is at most 1.
- The strength row, and "Normal scale" and "Roughness" while a variance is
  in use, call `leave_compression()` at `IsItemDeactivatedAfterEdit()`:
  one ORM encode per drag; during the drag the levels keep the old widening.
- The Output node does nothing: its one bake has no partner normal bake.
  It shows no row and reports nothing.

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
   255 for it and makes the check of "A bake that is not XYZ" (the bool
   and error text, `Refused_bake`, the node's reason line and serial);
   `c_bake_encode_recipe_version` 3 -> 4. Smoke test, `section_compression`:
   a material whose normal bake reads back with B = 0 keeps an uncompressed
   normal slot, the report names it, the log has the error line once. Check:
   `scripts/texture_graph_smoke_test.py --only material_output,bake_key,stored_bakes,bake_format,compression`.
4. Editor: `Bake_filter_class`, `Bake_mip_choice`, `Bake_mip_settings`,
   `Bake_use::mip`, the `Bake_use` signatures, `make_bake_mip_key()` in both
   keys; the nodes hold default settings, no UI. `Item_keys.graph_bake`
   gains: keys differ by filter, by lobes for lanczos, not by lobes for box.
   Checks: `editor_asset_tests --gtest_filter=Item_keys.*`,
   `editor_texture_graph_tests --gtest_filter=Bake_key.*`.
5. Editor: the rows, serialization and change path on both output nodes.
   Export reads the default choice of each slot (step 4 left it so, since no
   node had editable settings): this step carries the node's own settings to
   `collect_graph_bakes()`, or an exported bake stops matching the
   compressed one.
   Smoke test: `section_material_output` sets `mip_filter` through
   `texture_graph_set_parameter`, reads it back and undoes it;
   `section_compression` checks, beside its `scene` parameter check (line
   4247), that the object survives save and load and that a changed normal
   filter gives the compressed normal texture other level 1 bytes.
   Check: the step 3 command.
6. `erhe::graphics`: `Mip_roughness_widening`, the box vector chain, the
   widening in `write_rgba8()`. `CHANGELOG.md`. Tests: a flat and a tilted
   constant normal field give the bytes of the chain without widening; two
   alternating normals at +-20 degrees give level 1 the formula's `g'`
   within 1 code; a noise field gives `g <= g' <= 1` at every level and
   level 0 unchanged; strength 0 and factor 0 change nothing; scale 2 adds
   more than scale 1; a smooth 8-bit sine field at `g` 0.1 adds at most 2
   codes (quantization of the normals). Check: as step 1.
7. Editor: `Bake_variance_use`, the `Bake_layout_pixels` fields, the second
   source in the three callers, the keys and the layout hash. The nodes pass
   no variance, so no key and no byte changes. `Item_keys.graph_bake` gains:
   the key differs by each of the four, and equals today's without a
   variance. Checks: as step 4.
8. Editor: the strength member (default 1), its row and JSON, the forced
   ORM bake, the compression drop of the two factor rows. Smoke test,
   `section_compression`: a material with a noise normal and a constant
   roughness has level 2 of its compressed metallic-roughness texture
   rougher than level 0, equal at strength 0, and unchanged level 0; a flat
   normal changes no level; the strength survives save and load; an Output
   node bound to a roughness slot is untouched. Check: the step 5 command.
9. Documents: `doc/erhe/graphics.md` "Image reduction" (content, filters,
   parameters, widening); `doc/editor/graph_texture.md` "Compressed bakes"
   (normal row, the settings, the block key, the refused bake, the
   widening); `doc/editor/texture_graph.md` "Material output" and the
   Output node (the rows). Check: `python3 scripts/check_doc_links.py`
   (`py -3` on Windows).
10. Final pass, once: `ctest -j 2 -LE "gpu|editor"`, the full
   `erhe_graphics_tests`, `editor_asset_tests`, `editor_texture_graph_tests`
   and `scripts/texture_graph_smoke_test.py`; `src/example`,
   `src/hello_swap` and `src/hextiles` build. Then delete this plan and its
   lines in `doc/plans/open_items.md` and `doc/README.md`.

Shipped bytes change first in step 3 (the normal slot's levels, every key
through the recipe) and, for the ORM levels below 0 of a material with a
linked normal, in step 8. Steps 1, 2, 4, 6 and 7 change none.

On the user's machine: the Windows / MSVC and Android builds, and the look
of each filter and of the widening at strength 0, 1 and 2 on a compressed
bake at a distance on a hardware GPU (this container's Vulkan is lavapipe,
about 190 ms per frame).

## Harness

`doc/agents/orchestration_harness.md` governs roles, briefs, reports, review
and integration; this section holds only what is specific to these steps. A
unit is one step; a brief copies the step's text and names the sections of
this plan the step refers to.

| Step | Coder | Lane | Why this model |
|---|---|---|---|
| 1 | `sonnet` | graphics | enum, rules and tests are given above; no choice left |
| 2 | `opus` | graphics | the kernel path's structure is open: weight tables, odd and 1-texel sizes, scratch, cost |
| 3 | `opus` | editor | the refusal crosses three callers, a worker task, the report and the node's state |
| 4 | `sonnet` | editor | types, signatures and key fields are named; scout B gives the call sites |
| 5 | `sonnet` | editor | follows the node's existing rows and JSON; the change path is stated |
| 6 | `sonnet` | graphics | class, formula and tests are given; a failed quantization bound is reported, not solved |
| 7 | `opus` | editor | where the second image is read and captured (readback, store task, released bakes) is a threading and ownership call |
| 8 | `opus` | editor | the forced ORM bake's life (bind, unbind, uses, keys) is stated as behaviour only |
| 9 | `sonnet` | editor | documents, from this plan and the coders' report lines |
| 10 | orchestrator | editor | runs the final pass itself |

Lanes and order:

- The graphics lane (steps 1, 2, 6) touches only
  `src/erhe/graphics/erhe_graphics/image_encoder.{hpp,cpp}`, its test file
  and `CHANGELOG.md`; the editor lane touches none of them. Each lane is
  sequential in itself.
- Dependencies: 3 needs 1; 4 needs 2; 5 needs 4; 7 needs 4 and 6; 8 needs 5
  and 7. So: 1 alone, then 2 beside 3, then 6 beside 4 and 5, then 7, 8, 9,
  10 alone. No other pair runs side by side.
- The editor lane is the main clone and its `build_ninja_linux_vulkan`. The
  graphics lane, while it runs beside it, is a worktree
  (`git worktree add ../erhe-lane-graphics -b local/lane-graphics`) with its
  own `build_ninja_linux_vulkan`, of which it builds the
  `erhe_graphics_tests` target only; it starts no editor, so the lanes
  share no port and no verify run. Step 1 runs in the main clone.
- No preparation commit is needed: the units add no source file and share
  no list.

Fable medium reviews, three, each over the commits since the last one:

- R1 after steps 1 to 3: the unit vector rules, the kernel path, the
  refusal; the first shipped bytes.
- R2 after steps 4 and 5: the keys (what is hashed, what is zeroed), the
  change path and its use of `leave_compression()`.
- R3 after steps 6 to 8: the widening's arithmetic against the shader, the
  second source across threads, the forced ORM bake.

At R1 and R3 `src/example`, `src/hello_swap` and `src/hextiles` are built.

Scouts, each before the brief it serves:

- A, `haiku`, before step 3: which graphs in the test scripts, creations
  and resources link a Material output normal pin or bind an Output node to
  a normal slot, and what node feeds each. Tells whether the refusal's 1 %
  share meets a two-channel bake in practice.
- B, `haiku`, before step 4: every site that constructs a `Bake_use`, calls
  `Bake_compressor::compress()`, `make_bake_layout_pixels()` or
  `make_graph_bake_use_key()`, or fills `Texture_key_inputs` for a graph
  bake. The list is step 4's scope.
- C, `sonnet`, before step 7: how `Graph_bake_store` creates and runs a
  store task and how a released bake is read back (which thread holds which
  pixels, when), so the brief can say where the normal image is captured.

Token use: five of the nine coded units run on `sonnet` because this plan
fixes their interfaces and tests, the lookups run on `haiku`, and Fable
reads three groups in place of eight diffs. `opus` is spent on the four
units that still decide structure (2, 3, 7, 8), where a wrong call costs a
rework of the units after it. The graphics lane builds one test target, not
the editor.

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
- `next_level_kernel()` is scalar but not slower than LANCIR, measured on a
  2048 chain in a Release build with box as the baseline: mitchell about
  1.08x, kaiser at 3 lobes about 1.3x, lanczos at 3 lobes about 1.4x. The
  narrower support outweighs LANCIR's vectorization.
- The widening assumes the material samples the normal and the
  metallic-roughness texture with one texture coordinate transform, and
  that its factors are the node's. A material edited afterwards (another
  normal scale, roughness factor or transform) keeps the baked widening
  until the node bakes again.
- A material with a linked normal and no ORM input gains an ORM bake and a
  bound metallic-roughness texture: one more texture per such material.
- Quantization of an 8-bit normal map reads as a small spread: a smooth
  surface at low roughness gains a code or two below level 0 (step 6 pins
  the bound).
- The 1 % share of the two-channel check and the missed case it states.
- The glTF load-time reduction and the prepared assets' basis_universal
  levels filter normal maps without normalizing or widening;
  `Mip_filtering::content` is what the first would set. Both are outside
  this plan.
