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
tests and `scripts/material_maker_import_verify.py`.

Left over from the first part: a graph whose bakes a scene load compressed
also keeps the uncompressed ones on the GPU (635 MiB for the 14 graphs;
`get_texture_graph_memory` counts them as intermediates). Step 3 removes
them.

Next: step 2 of "Build order". Of the bake cache the bake key (step 1) is
built; nothing is stored yet.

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

The editor asset of the scene's source file (`Editor_asset_registry`) holds,
per bake key, two items: the uncompressed bake and the bake in the editor's
native block format (`get_bake_slot_policy()`, the family the running device
samples). They need a new `Item_kind`, or the `texture` kind with a new
source; the kind number is stored, so it is chosen once.

- Scene load: each output whose item is present is uploaded, and its graph
  renders nothing. A missing item starts a bake run, which then stores both.
- The write happens on a worker, from pixels read back once, with the store's
  rules for a writer that does not get its turn (R5.6).
- The lookup of a graph with an SDF Render node waits until its Graph Mesh
  has published its function: before that the key is that of the graph
  without it. Such a graph bakes twice at a load today (two of the 14 graphs
  of `many.glb`: `01589_classica_stone_trim`, `00867_stylized_frozen_cliff`).
- A bake is stored under the key its output node had when it rendered, and
  only when that render succeeded; a Material output node keeps its previous
  texture on a failure and reports none.
- A scene without a source file has no editor asset and bakes as today, until
  its first save.
- Outdated items are unreferenced items, handled by the existing Drop
  Unreferenced; the prepared status has to count the bake items of the
  current graphs as referenced.

### B3. The scene property

`Scene_settings` gets the format of the graph bakes the editor uses:
`uncompressed` (default) or `native_compressed`. Changing it uploads the
other stored version and binds it, without a bake; the version no longer used
leaves the GPU. A missing version is made from the stored uncompressed one.

It replaces the compression every scene load requests
(`Graph_texture::request_compression_after_next_bake()`, decision D3 of
`doc/plans/mango_texture_compression.md`). With `native_compressed` a graph
shown in a window stays uncompressed while it is edited and takes the
compressed version when the window no longer shows it. The compress command
stays, for one graph.

The material layout of a compressed bake differs from the uncompressed one
(`Material_layout_snapshot`); a switch goes through the same apply and
restore as compress and edit do today.

### B4. The prepared asset carries the graph, not its bakes

The prepared asset stays read-only and written by Export alone. For a compact
download its Scene item holds the graph textures and their bindings, which is
the export setting `graph_textures` `load`. It becomes the default in place
of `prepare`, which stays for a scene whose author prefers a larger file over
a slower first launch. Export then bakes nothing for such a scene.

A graph refers to images and group assets, so with `load` the prepared asset
has to hold every input B1 names; an image only a graph samples is not a
material's Texture item today.

### B5. The cache database

A prepared run keeps what it computes in a writable cache database: an
`erhe::asset_store` container, one file, with the key rules of B1.

- First launch: lookup misses, the graph bakes under the budget, the result is
  compressed for the device, stored, and the uncompressed pixels are dropped:
  a prepared run needs the device's version alone.
- Later launches: lookup hits, upload, no bake, no shader compile for it.
- The file can be deleted at any time; everything in it is made again. A file
  with another format version or a damaged one is recreated empty, as
  `Open_mode::editor_read_write` does. A failed write is logged and the run
  goes on.
- Location: a writable directory of the app, never beside the prepared asset,
  which may be in a read-only place. On Quest that is the app's own storage;
  a cache directory the system may empty is acceptable.
- One file for all scenes, so scenes share results; content keys make that
  safe.
- Size limit: two properties of the scene beside the one of B3, the limit on
  a PC (default 2 GiB) and on Quest (default 512 MiB). The Scene item of a
  prepared asset carries them, since the prepared run is what reads them.
  The file is shared, so the limit in force is that of the open scene, the
  largest one when several are open; it is applied after a write, and the
  least recently used items go first, but none an open scene uses. An item
  carries no time of last use today; the store needs one.

`doc/plans/prepared_assets.md` R11.7 is the requirement; it is an exception
to R11.3 ("derives nothing at load").

The editor could use the same cache for a scene without a writable editor
asset; the fallback of R2.5 covers that case already, so it does not.

## Build order

1. **Bake key** (B1): built. The gates are the `bake_key` section of
   `scripts/texture_graph_smoke_test.py` and `Bake_key.*` of
   `editor_texture_graph_tests`; the keys of `many.glb` are equal in two
   editor processes.
2. **Editor asset** (B2): store both versions after a bake, look up at load.
   Gate: the second load of `many.glb` ("Recipes") renders no graph target
   (`peak_released_intermediate_bytes` 0) and its materials are identical to
   the first load's.
3. **Scene property** (B3), and the release of the version not in use. Gate:
   a switch in both directions without a bake, GPU bytes matching one version;
   the `compression` section of the smoke test, rewritten for the property.
4. **Cache database** (B5): library use, location, the two limit properties.
   Gate: a lowered limit drops the least recently used items and nothing in
   use; a
   prepared run's second start bakes nothing; a deleted, a damaged and an
   unwritable cache file each still give a correct run; the prepared asset's
   bytes are unchanged by a run.
5. **Export default** (B4): `graph_textures` `load`, with every graph input in
   the prepared asset. Gate: `prepared_asset_verify.py --only-graph-textures`
   extended by the prepared run; the size of the prepared asset against
   `prepare`.
6. **Quest**: first and second launch times and the memory peak of the first
   (the 512 MiB budget is a desktop figure). Needs the headset.
7. **Final pass**: the suites of `AGENTS.md` "When to run the slow test
   suites", `material_maker_import_verify.py`, the user's windowed test.

Each step moves what it builds into `doc/editor/graph_texture.md`,
`doc/editor/prepared_assets.md` or `doc/erhe/asset_store.md`; the last one
deletes this plan.

## Later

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
- A run killed by a timeout does not stop its editor: check for one before
  the next run.
- Replay of the failed session, and the load of `many.glb`, a scene of its 14
  graphs: import the `.ptex` files with MCP
  `texture_graph_import_material_maker` (`material` `create`), save, load in a
  new editor, read `get_texture_graph_memory`. Graphs with heavy buffers:
  `01589_classica_stone_trim`, `00598_flat_cut_stone`, `00512_complex_stone`.
