# Texture graph bakes: GPU memory and the bake cache

Status: in progress

What a texture graph keeps in GPU memory, and where its baked textures are
stored so that a later start does not bake them again. Extends
`doc/editor/graph_texture.md` and `doc/editor/prepared_assets.md`. The bake
cache is meant to hold geometry graph results later ("Later" below).

## State

Built, and described in `doc/editor/graph_texture.md` "Baking" and
"Residency":

- `Texture_graph_baker` evaluates and bakes the graphs, window open or not;
- only a graph a Texture Graph window draws keeps its intermediate textures;
  every other graph releases them when its bake is done;
- one graph no window shows bakes at a time, in the order of its passes with the
  lowest peak of memory ("Bake schedule", 2026-12-14).

Results: the session of 2026-12-12 that ran out of memory with 8.26 GiB of
texture graph targets leaves 688 MiB; loading a scene of its 14 graphs, which
ran out of memory before, peaks at 2.4 GiB of intermediates.

Verified: `scripts/texture_graph_smoke_test.py` 841 of 844 (the three
failures, two `implicit-conversions` and one `nonfinite`, also fail before
the change), `prepared_asset_verify.py --only-graph-textures` 24 of 24, and
18 material channel images of five graphs byte-identical to the former
editor's. The user's windowed test is closed (2026-12-12). Not run: the unit
tests.

Steps 1 and 2 (2026-12-12): the smoke test sections `compression`,
`residency`, `bake_key`, `stored_bakes`, `sdf_render`, `graph_texture_asset`,
`material_output` and `output_node` pass (176 checks), and
`prepared_asset_verify.py --only-graph-textures` 25 of 25. The whole smoke
test was not run since. The user has not tested them in a window yet.

Step 3 (2026-12-12): the section `bake_format` was added and passes with
`compression`, `residency` and `stored_bakes`; `prepared_asset_verify.py
--only-graph-textures` 26 of 26, and `material_maker_import_verify.py` passes.
The user has not tested it in a window yet. The scene of the 14 graphs holds 688 MiB of
bakes uncompressed and 194 MiB in `native_compressed`; a switch takes 4 s
(Debug) and bakes and encodes nothing.

Step 4 (2026-12-12): `prepared_asset_verify.py --only-graph-textures` 64 of
64, with the prepared run's starts; the smoke test sections of step 3 and
`Derived_data_cache_test.*` / `Select_cache_drops.*` of `editor_asset_tests`
pass. Not run: a prepared run on the Quest, and the rows "Cache Limit (PC)" and
"Cache Limit (Quest)" in a window.

Step 5 (2026-12-12): `prepared_asset_verify.py --only-graph-textures` 72 of
72. Of the scene of 14 graphs two are exported as their bakes (SDF Render);
the prepared asset is 0.8 MB, its first start on a desktop (Debug) bakes in
38 s with a peak of 2.4 GiB of intermediates, the second takes 4 s and bakes
nothing, and the cache file is 82 MiB. A scene that has export settings keeps
the `graph_textures` value it was saved with.

Resumed (user, 2026-12-12, after the faster tests work): steps 6 and 7 of
"Build order". `texture_graph_smoke_test.py` passes 1014 of 1014 on macOS
with KosmicKrisp in the repository root (2026-12-13): the two
`implicit-conversions` pixel checks expected red where a color to grayscale
link takes the channel average, and the reloaded asset check did not wait
for the loaded graph's bake. On Linux it passes 1138 of 1138 (2026-12-14):
the `nonfinite` failure was the count itself, whose test in the shader
NVIDIA's compiler removed. The test
times and how to run scripts side by side are in
`doc/plans/test_process_launches.md`; a Release tree with tests exists
beside the Debug one. The
windowed user test of steps 1 to 5 is replaced by measurements (user,
2026-12-14: the logs and times show it better), Linux Debug, scene of 14
graphs, the rows driven in the UI: a reload takes 3.2 s, 13 graphs from the
editor asset, nothing encoded; the "Texture Graph Bakes" row switches
687 MiB to 210 MiB in 1.9 s and back in 1.7 s, nothing baked or encoded; the
two "Cache Limit" rows take a typed value; a `pc` prepared asset without its
source starts in 25.3 s, then in 2.3 s with 11 graphs from the cache database.

Step 6 (Quest 3, release APK, 2026-12-14, off-head, `load_scene` of the Quest
export of the 14 graph scene: 12 graphs, 2 as their bakes), before and with the
bake schedule:

| | First start, before | First start | Second start |
|---|---|---|---|
| load until idle | 46 s | 48 s | 5.0 s |
| graphs from the cache database | 0 | 0 | 11 |
| peak of released intermediates | 2440 MiB | 500 MiB | 0 |
| GPU memory (kgsl) before / peak | 593 / 3416 MiB | 596 / 1317 MiB | 597 / 860 MiB |
| least available system memory | 855 MiB | 2332 MiB | 3226 MiB |
| main loop stalls (watchdog, over 5 s) | 1 | 0 here, 1 in 3 of 6 later runs | 0 |

On the desktop the 14 graphs peak at 501 MiB in place of 2441 MiB, in the same
time, and the 48 stored bakes whose keys did not change are byte-identical.
`00595_generic_rock` has no bake on the desktop either. The largest graph has
textures of 2457 MiB in all; no order of its passes is below 418 MiB, so less
needs another means: memory shared by textures of different shapes, a texture
rendered twice, or buffers at the size their consumers need.

## Rulings (user, 2026-12-12)

- **Residency**: "Only graphs that are shown in editor shall have
  intermediate GPU resources in memory."
- **Editor assets**: "filesystem / editor assets database shall be used as a
  cache: editor assets shall store uncompressed and compressed version of the
  textures, and editor shall be able to switch between them via property
  change in Scene." The default is uncompressed, the other value the
  editor's native compressed format.
- **Prepared assets**: "the prepared asset database shall remain read-only,
  but filesystem - possibly via a new "cache" database - shall store baked
  texture graph (and later geometry graph) and possibly other data that can
  be derived via computation."
- **Goals**: the prepared asset, the distribution format, stays compact to
  keep the download small; a slower first launch is accepted; bake results
  are cached to a file so that later starts skip the baking.

- **Details** (the user accepted the proposed choices, 2026-12-12): an edit's
  bake is stored at Save Scene, not after every edit, so a dragged slider does
  not write megabytes per step; the uncompressed item holds level 0,
  Zstandard compressed, and the GPU makes the mip levels at upload as a bake
  does; the cache database drops the least recently used items first.
- **Cache size limits**: "Make cache size limits properties in Scene."

These replace the earlier reading of a scene property that chooses between a
stored copy and a re-bake at Export: an editor asset always stores both
versions.

## Design

### B1. A key made from the inputs

Built: `doc/editor/graph_texture.md` "Bake keys". The `graph_bake` texture
key of `make_texture_key()` hashes the baked pixels and stays what an Export
puts; the lookup before a bake uses the bake key. The item key of a stored
bake adds to it, for a compressed version, the block format, the channel
layout and `c_bake_encode_recipe_version`.

Drivers may differ in the last bit of a render; the device is no key input,
since a cache file stays on the machine that made it, and an editor asset
copied to another machine is meant to be used there.

A bake without a key is made and not stored.

### B2. The editor asset stores both versions

Built: `doc/editor/graph_texture.md` "Stored bakes".

### B3. The scene property

Built: `doc/editor/graph_texture.md` "Bake format".

### B4. The prepared asset carries the graph, not its bakes

Built: `doc/editor/prepared_assets.md` "Graph textures".

### B5. The cache database

Built: `doc/editor/prepared_assets.md` "Cache database".

## Build order

1. **Bake key** (B1): built. The gates are the `bake_key` section of
   `scripts/texture_graph_smoke_test.py` and `Bake_key.*` of
   `editor_texture_graph_tests`; the keys of `many.glb` are equal in two
   editor processes.
2. **Editor asset** (B2): built. The gates are the `stored_bakes` section of
   `scripts/texture_graph_smoke_test.py` and the `graph_bake` check of
   `prepared_asset_verify.py --only-graph-textures`; the second load of
   `many.glb` makes no intermediate texture and takes 6.1 s in place of 37 s.
3. **Scene property** (B3): built. The gates are the `bake_format` section of
   `scripts/texture_graph_smoke_test.py` and the released bakes check of
   `prepared_asset_verify.py --only-graph-textures`.
4. **Cache database** (B5): built. The gate is `phase_cache_database()` of
   `prepared_asset_verify.py --only-graph-textures`.
5. **Export default** (B4): built. The gate is `phase_graph_inputs()` of
   `prepared_asset_verify.py --only-graph-textures`.
6. **Quest**: run ("State").
7. **Final pass**: the scripts pass (Linux Vulkan Debug, 2026-12-14): `ctest`
   177 of 177, `texture_graph_smoke_test.py` 1138 of 1138,
   `material_maker_import_verify.py` 342 of 342 without its `.usda` legs,
   `prepared_asset_verify.py` 403 of 403. The windowed checks are done ("State").

Each step moves what it builds into `doc/editor/graph_texture.md`,
`doc/editor/prepared_assets.md` or `doc/erhe/asset_store.md`; the last one
deletes this plan.

## Later

- A group file a graph uses could be written as an embedded group, so that the
  graph is exported rather than its bakes.
- Compiled programs in the assets (user, 2026-12-14: "Editor and prepared
  assets could store compiled and potentially optimized spir-v for each graph
  node, so that those can be skipped on (re)load"). A load that finds its bakes
  compiles no graph program, so only a first start and an edit gain. Measured
  on the Quest (2026-12-14, the 12 graphs baked in every run, two runs each;
  what is kept from the run before):

  | Kept | Load until idle | Editor start to frame 12 | Compile steps, wall time (CPU time) |
  |---|---|---|---|
  | nothing | 47.6, 50.2 s | 10.5, 10.8 s | 7.4 s (glslang 4 s, SPIR-V optimizer 19 s, pipelines 15 s) |
  | SPIR-V | 46.6, 46.4 s | 6.0, 5.8 s | 3.2 s (pipelines 15 s) |
  | SPIR-V and pipeline cache | 45.9, 46.0 s | 2.2, 2.1 s | 0.1 s |

  SPIR-V in the asset gains 1 to 4 s of 48 s, since the compiles run on worker
  threads beside the bakes. `Spirv_cache` already does this on one machine; its
  key is a `std::hash` of the final source, so an asset made on another
  platform needs a portable key.
  The user keeps the intention (2026-12-14); the baker now waits 0.7 to 1.6 s for
  programs in a first start of 36 s, so the gain is about that.

  Open ruling, asked 2026-12-14: prepared assets alone (recommended: the PC's
  Export holds the Quest's modules, which is where the gain is) or editor assets
  too (they help a scene moved to another machine; each machine has its
  `Spirv_cache`). Nothing is built yet. What is known:
  - The seam is `Texture_renderer::build_stages()`, which calls
    `erhe::graphics::build_shader_stages()`; `Glslang_shader_stages::try_load_all_from_cache()`
    is what a hit skips (parse, link, SPIR-V generation and optimizer).
  - The Quest compiles with other settings than a PC: no debug info
    (`c_spirv_debug_info`) and the optimizer on, so an Export has to compile for
    its target, not copy its own cache.
  - The key has to be portable (`erhe::hash::Content_hash`, not `std::hash`) and
    name the source, the settings, and the glslang and SPIRV-Tools versions.
  - To check first: `Shader_stages_create_info::final_source()` and
    `get_built_in_resources()` read the device, so whether a graph program has the
    same final source on both is not known. Compare the two for one program.
  - The modules go into a new `Item_kind` (the values are stored: append).
  - The 12 graphs have 160 programs.
- Where a first start spent its time before the cheaper shaders below (Quest 3,
  2026-12-14, the 12 graphs, two runs of `texture_graph_bake_profile` within 2 %
  of each other):

  | The baker | Time | Share |
  |---|---|---|
  | renders passes | 20.3 s | 44 % |
  | waits for frames in flight to free textures | 16.4 s | 36 % |
  | waits for the former graph's compression and store | 6.0 s | 13 % |
  | is done, the last compression and store run | 2.6 s | 6 % |
  | waits for programs | 0.5 s | 1 % |
  | session | 45.9 s | |

  The passes take 25.7 s of GPU time, 56 % of the session: one pass of
  `01310_dune_bricks` (1024 x 1024) 5.7 s, the 5 longest of 321 passes 43 %, the
  20 longest 67 %. The 40 encodes take about 8.5 s when no bake runs beside
  them. Writing takes 1.9 s, reading back 0.7 s, the schedule 0.1 s.
- Cheaper shaders with the same result (`doc/editor/texture_graph.md`
  "Following Material Maker upstream", 2026-12-14) take the passes from 25.7 s to
  20.8 s of GPU time and the load from 47 s to 41 s. The longest passes left:

  | Pass | GPU time | What it does |
  |---|---|---|
  | `01310_dune_bricks` Multi Warp, 1024, `exact` | 4.1 s (was 5.7) | 94 steps, 3 reads each of a 9 octave Voronoise that is inlined |
  | `00598_flat_cut_stone` HBAO, 2048 | 1.7 s | 128 scattered reads of a one-channel buffer |
  | `00593_stone_wall_trimsheet` nested tilers, 1024 | 1.2 s | a tiler in a tiler |
  | `00598_flat_cut_stone` albedo, 2048 | 1.1 s | many inlined Perlin FBM layers |

- Multi Warp's heightmap is buffered by default, with `exact` as a choice of the
  scene and of the node (user, 2026-12-14; `doc/editor/texture_graph.md` "Faster
  and exact evaluation").
- With it the passes take 16 s of GPU time and the load 36 to 37 s; the longest
  frame is 1.9 s, and no stall is reported. A frame renders at least one pass;
  rendering a long pass in tiles over several frames is left for a graph that
  needs it (or an `exact` scene, where the Multi Warp pass is 4.1 s).
- On the desktop (Debug, RTX 5070 laptop) the same load is the other way round:
  8.0 s of GPU time for the passes of 41.6 s, and 30.1 s waiting for the store
  tasks, which run one at a time.
- Geometry graphs (`doc/plans/open_items.md` Work order item 45): the same
  residency, and their output meshes in the editor asset and the cache
  database under an input key.
- Other computed data of a prepared run, such as the Raytrace BVHs it builds
  when the stored ones do not fit the build (R11.4).

## Recipes

The editor is `build/Ninja_Vulkan_Debug_clang/bin/editor` or any other Vulkan
build; the scripts launch and stop their own.

- `scripts/texture_graph_smoke_test.py --editor <editor>`: about 90 s; `--only
  residency` for the release rules. A section that reads a node's own texture
  needs the window in front: `fresh_graph()` shows it, because the viewport of
  a loaded scene covers its dock tab. Waiting for a hidden graph's node to
  render waits forever.
- `--only bake_format,compression,residency,stored_bakes` is the quick check of
  steps 2 and 3. Prepared runs of an Export with `graph_textures` `load`:
  `phase_cache_database()` in `scripts/prepared_asset_verify.py`, in a working
  directory with a `cache/` of its own.
- A run killed by a timeout does not stop its editor: check for one before
  the next run.
- Replay of the failed session, and the load of `many.glb`, a scene of its 14
  graphs: import the `.ptex` files with MCP
  `texture_graph_import_material_maker` (`material` `create`), save, load in a
  new editor, read `get_texture_graph_memory`. Graphs with heavy buffers:
  `01589_classica_stone_trim`, `00598_flat_cut_stone`, `00512_complex_stone`.
