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
- the bakes of the graphs no window shows queue under a 512 MiB budget.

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
"Build order". Start with `texture_graph_smoke_test.py`, which fails four
checks with the Debug and the Release editor at e2a85fa9a, run in a scratch
working directory (`git archive HEAD config`, `res`, `src` and the two
shader caches linked): `implicit-conversions` "rgba -> f takes red" and
"output f pin takes red" (pixel 102, expected 204), "reloaded asset keeps
the cross-type link and bakes" (the reloaded asset has no output) and
`nonfinite` "sqrt(-1) is NaN in every texel" (0 texels). Whether they fail
in the repository root, and since which commit, is not known. The test
times and how to run scripts side by side are in
`doc/plans/test_process_launches.md`; a Release tree with tests exists
beside the Debug one. The user has not
tested steps 1 to 5 in a window yet: a reload that bakes nothing, the "Texture
Graph Bakes" switch, the two "Cache Limit" rows, and a prepared asset started
twice with its source moved away. Every build and check listed above is of
commit 6449c4b75 or earlier; the smoke test was not run after step 4.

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
6. **Quest**: first and second launch times and the memory peak of the first
   (the 512 MiB budget is a desktop figure). Needs the headset.
7. **Final pass**: the suites of `AGENTS.md` "When to run the slow test
   suites", `material_maker_import_verify.py`, the user's windowed test.

Each step moves what it builds into `doc/editor/graph_texture.md`,
`doc/editor/prepared_assets.md` or `doc/erhe/asset_store.md`; the last one
deletes this plan.

## Later

- A group file a graph uses could be written as an embedded group, so that the
  graph is exported rather than its bakes.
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
