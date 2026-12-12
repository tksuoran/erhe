# Texture graph GPU memory: only final bakes stay resident

Status: in progress

This plan changes how long the render targets of a texture graph live
(`doc/editor/texture_graph.md`, `doc/editor/graph_texture.md`). Today every
node of every `Graph_texture` keeps its render target for the life of the
node; after this plan a graph holds only its final bake outputs, unless the
Texture Graph window shows it or a bake of it is running.

## The failure that motivates it

The editor run of 2026-12-12 (Vulkan Debug, RTX 5070 laptop, 12 GiB heap)
ended with `vmaCreateImage() failed with -2 VK_ERROR_OUT_OF_DEVICE_MEMORY`
(debug label `texture graph target`) right after the 15th
`texture_graph_import_material_maker` import of the session (one every 30 to
60 s, 10:27 - 10:36). The VMA dump written at the failure:

- process usage 11.30 GB of an 11.32 GB budget; main allocator 10.52 GB in
  1179 allocations;
- 976 of them are `texture graph target`: **8.26 GiB**; the next largest
  owner is the shadow maps (320 MiB);
- by size: 164 x 32 MiB (2048 x 2048 RGBA16F, the buffer node default
  format at the largest size), 112 x 8 MiB, 30 x 21 MiB and 23 x 11 MiB
  (mip chains), 6 x 64 MiB, and 549 x 64 KiB (128 x 128 thumbnails, 34 MiB
  together: the thumbnails are not the problem, the buffer, iteration and
  group targets are).

A Material Maker graph routinely holds 0.3 - 0.8 GiB of buffer targets at
2048 x 2048, so a dozen imported graphs exhaust a 12 GiB GPU, although each
graph's final output is one to six textures.

## Rule (user, 2026-12-12)

"Texture graphs don't consume memory, other than final bake output, unless
graph editor window is open, or temporarily when graph texture is loaded and
final bake is in progress. When bake is ready, the intermediate resources
shall be released."

## What holds GPU memory today

| Holder | Textures | Kind |
|---|---|---|
| `Texture_graph_node::m_preview_texture` (every node with a descriptor) | thumbnail, 64 - 512 px, display scaled | intermediate |
| `Texture_buffer_node` (through `m_preview_texture`) | the buffer target, its size and format, optional mips | intermediate |
| `Texture_iterate_*_node::m_targets`, `m_published_input` | four ping-pong targets plus the published input | intermediate |
| `Texture_group_node` and its inner graph | the inner nodes' targets | intermediate |
| `Texture_sdf_render_node`, `Texture_image_node::m_codes` | their renders | intermediate |
| `Texture_output_node` | the bake (`m_registered_texture`), `m_compressed_texture` | final: the compressed copy when there is one, else the bake |
| `Texture_material_output_node` | per slot `target` (== `registered`), `m_orm_target`, `m_compressed[5]` | final, as above |
| `Texture_graph_window::m_group_document` graph | all of the above | window only |
| a `Graph_texture` removed from its content library (delete, undo of an import) | all of the above, kept by the undo stack | should hold nothing |

Destruction is safe at any time on the main thread: the Vulkan texture
defers the release of its image through the device's completion handlers
(`vulkan_texture.cpp`), so dropping a `shared_ptr` right after recording a
draw that samples the texture is correct.

## Design

### D1. Residency per graph

A `Graph_texture` is **resident** while the Texture Graph window is visible
and edits it (its target, or the group document it shows). Every other graph
is **released**: its nodes hold no texture except the final outputs of its
output nodes.

An open window does not make the other graphs resident (ruling Q1).

### D2. Bake run of a released graph

A released graph whose output nodes need a render (load, import, an MCP
edit, an undo, a change of its users) gets a *bake run*:

1. The run renders only what the output nodes' compositions need: the
   sampler sources upstream of the output nodes (buffer, iteration, group
   inner targets, SDF render) in topological order, then the output nodes.
   Plain nodes are inlined into the output's composition and render no
   thumbnail in a released graph.
2. The run spans frames while `Graph_texture::has_pending_bake()` is true (a
   program compiling, an iteration run continuing) and while a compression
   request of a load stands and has not been served.
3. When it ends, `Graph_texture::release_intermediates()` drops every node's
   texture except the final outputs; the node keeps its composition and
   parameters, so the next run re-creates its targets.

The same release runs for a resident graph when it stops being resident
(D4), after its run, if one is going.

### D3. A budget for the running bakes

Built: `doc/editor/graph_texture.md` "Residency". Bakes queue, and while the
released graphs hold the budget only the oldest renders. Below the budget
they run side by side, so their programs still compile in parallel.

### D4. Window visibility

- The window becomes visible (its first `imgui()` after `hidden()`), or its
  target changes: the new target becomes resident and marks its nodes for a
  thumbnail render, so the canvas fills in over the next frames.
- `hidden()`, or the target changes away: the old target becomes released;
  `release_intermediates()` runs at once, or when its bake run ends.
- Closing the group document releases its graph.

These are change-driven transitions (`AGENTS.md` "No 'update each frame'
patterns"): nothing polls residency per frame.

### D5. Final output format and the source of an Export

Two properties of the scene (`Scene_settings`, shown in Properties for the
scene, set by MCP `set_scene_settings`, saved with the scene) decide what a
bake run leaves behind and what an Export of a compressed graph reads.

- **Final bake format** (ruling Q3): `uncompressed` (default) or
  `editor_native` (the block family the running device samples, BC or ASTC
  4x4, by `get_bake_slot_policy()`). It applies to every bake run of the
  scene: a load, an import, an edit. It replaces the load trigger of
  decision D3 in `doc/plans/mango_texture_compression.md`
  (`request_compression_after_next_bake()`), so a scene with the default
  loads uncompressed. The compress command stays, for one graph.
  A resident graph is compressed when it stops being resident, not on each
  edit.
- **Export bake source** (ruling Q2): `stored_copy` (default) or `rebake`.
  Read when the final output is compressed, since the uncompressed bake is
  released then:
  - `stored_copy`: before the release, the uncompressed level 0 is written
    into the scene's editor asset as an item, and an Export reads it from
    there. A scene without an editor asset (never saved) holds no copy, and
    its first Export re-bakes;
  - `rebake`: no copy is stored; making the prepared asset starts a bake
    run and reads the fresh uncompressed bake.

With an uncompressed final output the bake on the GPU is the final output,
and Export reads it as it does today, with either value.

What else reads the uncompressed bake of a compressed graph: an edit, or a
change of the output node's material or scene, bakes again anyway; a change
of the graph's users (another slot kind) marks the output nodes for a bake
run instead of binding a kept target again.

The MCP readbacks of a node's render (`texture_graph_export_png`) in a
released graph start a bake run that also renders the sampled textures of
that node; the tool answers "pending" until they are rendered, as it does for
a pending program, and the intermediates are released after the readback.

### D6. Removed graphs hold their final bakes alone

A `Graph_texture` that leaves its content library (delete, undo of create or
import, scene close) releases its intermediates and keeps its final outputs, which a redo or an
undo of the removal binds again.

### D7. The bake driver leaves the window

`Texture_graph_window::update()` evaluates and bakes every graph and owns
the shared `Texture_renderer` whether or not the window is open
(`doc/editor/graph_texture.md` "Future work"). The bake runs, their queue
and the residency of D1 move into a non-window part, `Texture_graph_baker`,
which owns the renderer; the window tells it which graph is resident. This
is a move without a change of behavior and comes first, so the later steps
do not grow the window further.

## Build order

Steps 1, 2, 3 and 5 are built (`doc/editor/graph_texture.md` "Residency"); step
4 is next. Until it is built, a graph a scene load compressed also keeps its
uncompressed bakes (635 MiB for the 14 graphs). Replaying the
failed session's 14 imports leaves 688 MiB of final bakes and no
intermediates.

1. **D7**: `Texture_graph_baker` part owns `Texture_renderer` and the per
   frame evaluate and bake loop; the window calls it. No behavior change;
   the texture graph unit tests and `scripts/texture_graph_smoke_test.py`
   (its section groups) stay green.
2. **Accounting**: an MCP query of texture graph GPU memory per graph:
   resident or released, bytes of final outputs, bytes of intermediates,
   bake run state. Every later gate reads it. (The per-texture breakdown of
   `doc/plans/texture_memory.md` covers the rest of the editor; this query is
   texture graph only.)
3. **D1 + D2 + D4 + D6**: bake runs that render only what the outputs need,
   `release_intermediates()` at the end of a run, residency of the graph the
   window shows, removed graphs release everything. D4 belongs to this step:
   without it the window's own graph would lose its thumbnails. Gate: headless, window closed, one import of a buffer-heavy
   `.ptex` (`00512_complex_stone.ptex`, 68 nodes): after the run the graph
   holds only its final outputs; the render of a mesh using its material is
   unchanged (pixel compare against the pre-change render); undo of the
   import leaves 0 bytes.
4. **D5**: the two scene properties; release the uncompressed bake after
   compression; the stored copy in the editor asset; users change re-bakes. Gate: the `compression` section of
   `texture_graph_smoke_test.py`, `prepared_asset_verify.py
   --only-graph-textures`.
5. **D3**: queue of bake runs. Gate: load a scene with several graph
   textures; the per-frame peak of intermediates is one graph's.
6. **Final pass**: replay the 2026-12-12 session headless: the same 15
   `texture_graph_import_material_maker` imports in order, window hidden,
   then again with the window shown on each new graph. Texture graph memory
   after each import equals the sum of final outputs (plus the resident
   graph's intermediates in the second pass); no out-of-memory. Then the
   whole texture graph suites (`AGENTS.md` "When to run the slow test
   suites") and the user's windowed test.

Each step updates `doc/editor/texture_graph.md` / `doc/editor/graph_texture.md`
for the behavior it changes; the last one deletes this plan.

## Rulings (user, 2026-12-12)

- **Q1** (which graphs are resident): "Only graphs that are shown in editor
  shall have intermediate GPU resources in memory."
- **Q2** (what an Export of a compressed graph reads): "Make this controlled
  via new property in Scene, default store copy in editor asset, re-bake in
  prepared asset". Read as one property with two values, the first the
  default (D5).
- **Q3** (compression of the final output): "Make this also controlled via
  new property in Scene. Default uncompressed, other option is editor native
  compressed format." Read as deciding every bake run, a load included, so
  it replaces the compression every load does today (D5).
