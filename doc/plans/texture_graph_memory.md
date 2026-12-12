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

Next: step 4 of "Build order", the cache database of a prepared run (B5). It
is not started and needs no answer from the user first.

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

Where the code stands for it:

- `Scene_root::is_prepared_run()` tells the scenes that use the cache. Their
  graphs get `Graph_texture::on_loaded()` as in any glTF load, and
  `Graph_bake_store::find_editor_asset()` returns null for them: `install()`
  finds nothing, nothing is stored, and `release_stored()` keeps the
  uncompressed bakes.
- `Graph_bake_store` takes a `std::shared_ptr<Editor_asset>` in `Request`,
  `Task`, `Stored_bake` and `read_compressed()` but uses its `Asset_store`,
  its path for logs and `invalidate_item_catalog()`: the cache is a second
  kind of holder there.
- `install()`, `release_stored()` and `restore()` expect the uncompressed
  item, which the cache does not hold. In a prepared run the compressed items
  alone have to count as stored, and an uncompressed bake that is needed
  again (`restore_uncompressed()`) comes from a bake.
- A bake no block format serves (no use, conflicting slots, no encoder on the
  device or backend) has no compressed item: what the cache stores for it is
  open; storing the uncompressed one is the plain choice.
- `Texture_graph_baker::get_wanted_format()` reads the scene's property; a
  prepared run wants `native_compressed` whatever it says.
- The `item` table of `erhe::asset_store` has no time of last use. A column
  changes the container's format version, which the editor and prepared assets
  share; a record or a table of the cache alone does not.
- Where the limits are applied, the items in use are those of
  `collect_graph_bake_item_keys()` over the open prepared runs.

The editor could use the same cache for a scene without a writable editor
asset; the fallback of R2.5 covers that case already, so it does not.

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
4. **Cache database** (B5): library use, location, the two limit properties.
   Gate: a lowered limit drops the least recently used items and nothing in
   use; a prepared run's second start bakes nothing; a deleted, a damaged and an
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
- `--only bake_format,compression,residency,stored_bakes` is the quick check of
  steps 2 and 3. A prepared run to start from: the `graph_load_run` part of
  `phase_graph_textures()` in `scripts/prepared_asset_verify.py`, an Export
  with `graph_textures` `load`.
- A run killed by a timeout does not stop its editor: check for one before
  the next run.
- Replay of the failed session, and the load of `many.glb`, a scene of its 14
  graphs: import the `.ptex` files with MCP
  `texture_graph_import_material_maker` (`material` `create`), save, load in a
  new editor, read `get_texture_graph_memory`. Graphs with heavy buffers:
  `01589_classica_stone_trim`, `00598_flat_cut_stone`, `00512_complex_stone`.
