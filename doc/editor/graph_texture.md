# Graph texture asset

Stability: mostly stable

A texture node graph is a first-class, selectable, serializable asset -
`Graph_texture` - that lives in a scene's content library, and a `Material`
slot samples it directly. This is the back-reference "does the material point
back to the texture graph?": the material holds a texture *reference* that the
renderer resolves every frame, and `Graph_texture` implements that reference.
`Texture_graph_window` owns no graph of its own; it edits the selected asset.

The texture graph itself - the codegen model, the node library and its
verification - is `doc/editor/texture_graph.md`. This document covers the asset, the
material seam and their persistence.

## The texture-source seam

`erhe::primitive::Material_texture_sampler` holds one
`std::shared_ptr<erhe::graphics::Texture_reference> texture_reference` per slot,
alongside that slot's sampler state and UV transform. There is no separate
plain-texture field: `erhe::graphics::Texture` implements `Texture_reference`
(returning itself), so an imported texture and a graph texture are the same kind
of value in a slot. All five PBR slots (base color, metallic-roughness, normal,
occlusion, emissive) take either.

`Texture_reference` (`erhe_graphics/texture.hpp`) is erhe's "indirection that
resolves to the current `Texture` each frame" seam: a pure virtual
`get_referenced_texture() const -> const Texture*`. `Imgui_renderer::image`
already consumes it, so a `Graph_texture` can be handed straight to ImGui for
previews. `erhe::scene_renderer::Material_buffer::update()` resolves the
reference fresh in each render pass, which is what makes the link live: editing
a graph re-bakes its output, and every material sampling it shows the new
texture with no push or observer machinery.

**Trap: the shader-variant key must agree.** `sampler_is_bound()` in
`erhe::scene_renderer`'s `shader_key.cpp` decides whether a material selects a
texture-sampling shader variant. A slot whose reference is set must count as
bound there, or the material picks the texture-less variant and the bound
handle is never sampled - the graph output uploads and nothing shows.

**Bake notification.** A holder registers itself with the reference it holds
(`Texture_reference_user`; `erhe::primitive::Material` does this from its slot
texture property), so `Graph_texture::add_user` / `remove_user` know the live
material slots bound to the graph. When a bake produces a *different* texture
object - not just new contents - the output node calls
`notify_referenced_texture_changed()` so every holder's record is rebuilt.

## `Graph_texture`

`Graph_texture` (`src/editor/texture_graph/graph_texture.{hpp,cpp}`) is
`Graph_asset<Graph_texture, Texture_graph, Texture_graph_node>` plus
`erhe::graphics::Texture_reference`. It owns the `Texture_graph` (links and
evaluation state), the node objects, the per-node canvas positions and the
asset name; the baked output belongs to its output node.
`get_referenced_texture()` returns that output node's current baked texture, or
`nullptr` when the graph has no usable output - which renders as an unbound
slot, that is, white.

- It is a distinct `Item_type` with its own content-library kind, which keeps
  plain textures (and `get_scene_textures`) separate from graph assets. Its
  kind scope, `Graph Textures`, sits inside the `Textures` scope, so a graph
  texture's library path is `Textures/Graph Textures/<name>`.
- It is the one item of a texture graph the user sees and binds. The baked
  output textures of its output nodes are content-library textures without
  `Item_flags::show_in_ui`: no item tree row, reference picker or drag source
  offers them, so a material slot set from the UI holds the `Graph_texture`,
  which a scene save persists (the `material_bindings` table). The Material
  output node still binds its own bakes into its material's slots and binds
  them again after a load.
- A slot samples the baked output as it is: a graph bound to a normal slot
  bakes the slot's tangent-space encoding, so one built from Material
  Maker's normal nodes passes them through `normal_map_convert` before its
  output, where the Material output node converts by itself
  (`doc/editor/texture_graph.md` "Material output"). Scenes saved before this rule are not migrated
  (user ruling, 2026-11-22).
- It is `not_clonable`, like `erhe::graphics::Texture`: a deep copy would need
  the node factory's `App_context`. Duplicating a graph goes through
  serialization instead.
- It is created undoably through `Item_insert_remove_operation`, from the UI
  and from the MCP `create_graph_texture` tool.
- Its USD type token is the erhe class name, written as a custom `typeName`
  (`doc/erhe/usd_compatibility.md`): USD has no prim type for this kind.

## Window edits the selected asset

`Texture_graph_window` resolves its target each frame from the selection and
draws that asset's graph in the shared ax::NodeEditor canvas, loading the
asset's node positions into it; it shows an empty state when nothing is
selected. The window keeps one default, window-owned `Graph_texture` that is
edited when no asset is selected. That default is a deliberate scratch surface:
the selected content-library asset always takes precedence and no material ever
references the default, so dropping it would only add a null-graph guard to
every window and MCP edit path.

The graph undo operations and the graph (de)serialization operate on a
`Graph_texture`, with the window supplying only the canvas positions.

## Baking

`Texture_graph_baker` (`src/editor/texture_graph/texture_graph_baker.{hpp,cpp}`,
`App_context::texture_graph_baker`) evaluates and bakes the graphs, whether or
not a Texture Graph window is open. Its `update()`, called once per frame,
iterates **every** `Graph_texture` in every scene's content library, and the
group asset open in the window. Evaluation is cheap string composition and
baking only happens for dirty graphs, so the idle cost is near zero - and a
material sampling an unedited or non-selected graph still gets a baked
texture, which matters right after a scene load. The baker owns the shared
`Texture_renderer` and creates it on first use, because it needs
`graphics_device`, which does not exist during part construction.

## Residency

The render targets of a graph live as long as something needs them (user,
2026-12-12: "Only graphs that are shown in editor shall have intermediate
GPU resources in memory."):

- A graph a Texture Graph window draws is **shown**: every node keeps its
  texture (thumbnail, buffer, iteration and group targets; the thumbnails
  come from a pool, `doc/editor/texture_graph.md` "Preview textures"). The window
  reports the graph it draws with `Texture_graph_baker::set_shown_graph()`
  when that changes: drawn, hidden (also behind another dock tab), another
  target, closed.
- Every other graph is **released**: it holds its final bakes, the textures
  of its Output and Material output nodes. While such a bake is pending
  (`Graph_texture::has_pending_bake()`) it waits for its turn, then a
  `Bake_run` renders it ("Bake schedule"), giving each texture back after its
  last reader. No thumbnail is rendered, and a graph without an output node
  renders nothing. An edit of a released graph renders every sampled texture
  again; a paused buffer renders its current input then, since its held image
  is an intermediate.
- A graph that leaves its library (delete, undo of an import, scene close)
  releases its intermediates the same way and keeps its final bakes for a
  redo.
- An MCP readback of a released graph (`texture_graph_export_png`,
  `texture_graph_export_material`) calls `hold_for_readback()` while it waits
  for the textures it samples: a `Bake_run` renders them before the waiting
  bakes and keeps them until a few frames after the last call.

MCP `get_texture_graph_memory` reports the final and intermediate bytes per
graph, the thumbnail sizes of a shown graph, the state of the thumbnail pool,
the number of renders and the peak of the released graphs; `get_async_status` counts the released graphs whose bake runs as
`texture_bakes`.

## Bake schedule

One released graph bakes at a time, with as little GPU memory as its passes
allow (user, 2026-12-14: "Only bake one texture graph at time. [...] do
something like data flow analysis for the nodes memory requirements, reuse
memory for buffers, minimize what needs to stay live").

- **Passes** (`Bake_run`, `bake_run.{hpp,cpp}`): the graph and its groups are
  flattened into one pass per sampled texture (a buffer, the sRGB copy of an
  image), per iteration zone with everything inside its loop, and per final
  bake: each channel of a Material output node is a pass of its own. A pass
  names the textures it reads, those it writes and what it needs beside them
  (a zone's second ping-pong target).
- **Order** (`make_bake_schedule()`, `bake_schedule.{hpp,cpp}`, no graphics):
  the order with the lowest peak of live bytes, a texture being live from its
  writer to its last reader and a final bake to the end. The search bisects on
  a limit. For one limit it walks the sets of finished passes, most advanced
  first, and runs at once every pass that fits under the limit and leaves no
  more live than before, which costs no order that fits. 2000 sets per limit;
  `Bake_schedule::lower_bound` is the limit below which the search proved
  there is no order. The log line "bake of <n> passes" reports the bytes of
  all textures, the peak and, where the two differ, that bound.
- **Reuse** (`Texture_target_pool`): a texture its last reader is done with is
  rendered into by the next pass of the same size, format and mip chain, in the
  same frame. The pool holds the planned peak: where a pass needs another shape
  it drops the free texture whose shape is used last, and waits for the frames
  in flight to let go of it. Below 64 MiB nothing waits.
- **Frames**: a frame renders passes of at most 2048 x 2048 texels together,
  and at least one. An edit ends the run before the graph is evaluated; the
  next run of a graph that was interrupted does not spread over frames, so a
  graph edited in every frame still bakes.
- **Next graph**: it starts once at most one former graph waits for its
  compression or its store, so the uncompressed bakes of many graphs do not
  pile up. The programs of the waiting graphs compile meanwhile
  (`request_bake_programs()`).

Not done: a texture rendered twice to free it in between, and memory shared by
textures of different shapes (aliased allocations).

## Bake profile

MCP `texture_graph_bake_profile` (`start`, `stop`) records where the time of
bakes goes; `bake_profile.{hpp,cpp}` holds one recording for the editor, off
until it starts. `scripts/texture_graph_bake_profile.py` summarizes the reply of
`stop` and writes a trace for ui.perfetto.dev.

- **Frames**: every update of the baker has one state, so the states add up to
  the session: `render` (at least one pass), `wait_programs`, `wait_memory`
  (textures of frames in flight), `wait_stored` (the lookup of stored bakes),
  `wait_former` (the former graphs' compression and store before the next
  graph), `finish` (compression and store alone), `idle`.
- **Spans**: `schedule`, `readback`, `layout`, `encode gpu` or `encode cpu`,
  `write`, `store task` (which contains the encodes and the write) and
  `format update`, each with its thread. They overlap the frames.
- **GPU**: the GPU time of each bake pass (`Bake_gpu_timers`), named by graph,
  node, pass and size. An `encode gpu` span is the time its thread waits, which
  includes the bake passes queued before it.

## Bake keys

Each bake of an Output or Material output node has a key made from what
decides its pixels (`src/editor/texture_graph/bake_key.hpp`), known without
baking: equal keys mean equal bakes. `Texture_graph_node::collect_bakes()`
makes them, one per channel a node bakes (`Node_bake::key`); the graph has to
be evaluated.

`Bake_key_builder` composes the graph as the bake does and renders nothing.
A key hashes the composed GLSL, its uniform values, the keys of the textures
it samples, and the target's size, format, filter and mipmap. The text holds
the node types, the links, the descriptors, group assets and SDF functions
by content, and the values hold the parameters, seeds and `$time`, so none
of them is listed anywhere. A node's name, place and id and the nodes that
are not upstream enter no text: the compose ids follow the walk.

What a sampled texture holds is its node's `make_sampled_key()`:

- a buffer: its input's composition and its target;
- an image: the content hash of its source image, the format and size it was
  loaded in; a texture without a source image has no key;
- an iteration zone: its init, its loop and its settings. Inside the loop
  the begin node stands for the previous image by the zone's number in the
  walk; outside, for the input of the last iteration.

A bake has no key when something it samples has none, when a texture it
samples failed to render, and while it shows an image a paused buffer holds
(`shows_held_image()`). `c_bake_key_render_version` is bumped when
`Texture_renderer` or a node renders other pixels for the same composition.

The key follows the graph as it is evaluated. After a scene load a Graph
Mesh publishes its SDF function some frames later, and the key of a graph
with an SDF Render node changes then, as its bake does.

MCP `get_texture_graph_memory` with `bake_keys` reports the keys; the 39
keys of the 14 graphs named above take about 0.4 s in a Debug build.

## Stored bakes

The editor asset of a scene (`doc/editor/prepared_assets.md`) holds the bakes
of its graphs, so that a load does not bake them again. `Graph_bake_store`
(`src/editor/texture_graph/graph_bake_store.hpp`, owned by the baker) keeps,
per bake key, an uncompressed item and one for each block-compressed version
the bake's material slots use in the family the device samples, encoded with
the scene's encoder choice. An item is of
kind `graph_bake`: its payload is one Zstandard frame (level 3) of level 0 of
the uncompressed bake, or of the full mip chain of a compressed one; its meta
names the format, size and level count.

- **Load**: a loaded graph (`Graph_texture::on_loaded()`) renders nothing
  until its bakes were looked up, one graph per frame. An output node whose
  bakes are all stored gets them (`install_bakes()`): they are uploaded into
  the targets a render would use, the GPU makes the mip levels as after a
  render, and the material is bound as after a bake. No node of a hidden
  graph renders then. A graph with an SDF Render node waits until its Graph
  Mesh has published the function (`is_waiting_for_source()`), since the key
  names the function.
- **Store**: Save Scene stores the bakes of every graph of the scene that the
  saved file's editor asset lacks; an edit stores nothing by itself. A load
  that baked stores too. A bake is read back on the main thread, one at a time; encoding,
  Zstandard and the write run on the background executor. A bake rendered
  again before its turn is skipped. `get_async_status` counts the graphs
  waiting.
- **Damage**: an item that cannot be read is removed with a warning; the
  graph bakes and stores it again.
- The items of earlier edits stay until Drop Unreferenced.

A prepared run keeps its bakes in the cache database
(`doc/editor/prepared_assets.md` "Cache database") instead
(`Bake_container`). It stores what the device samples alone: the compressed
versions, and the uncompressed item only of a bake that no slot samples
compressed. A load that baked stores; an edit does not.

A scene without an editor asset (no source file yet, a USD-backed scene)
bakes at each load. Loading the scene of the 14 graphs takes
6.1 s in place of 37 s (Debug build) and makes no intermediate texture; its
39 bakes and 48 compressed versions take about 240 MiB on disk.

## Bake format

`Scene_settings::graph_bake_format` (Properties "Texture Graph Bakes", MCP
`set_scene_settings`) is the version of the bakes the editor keeps on the GPU:
`uncompressed` (the default) or `native_compressed`, in the block family of
the scene's choice below. A graph has one version of each bake resident:

- **Uncompressed**: the bakes as rendered or uploaded, bound to the materials.
- **Native compressed**: the compressed versions are bound ("Compressed
  bakes"), from the editor asset where it holds them, else encoded by
  background jobs ("Encode jobs"); the uncompressed bakes stay bound until the
  blocks are ready. An
  uncompressed bake leaves the GPU when every slot that samples it samples a
  compressed version and the editor asset holds its item; the output node
  keeps where it is stored (`Stored_bake`). Without a stored copy - no editor
  asset, no bake key, an edit no save has stored yet - it stays, and
  `get_texture_graph_memory` counts it as an intermediate. A save that stores
  it releases it.
- **Shown**: a graph a Texture Graph window draws is uncompressed whatever the
  scene says, and takes the scene's format when no window draws it.
- **The compress command** (`texture_graph.compress`, menu Edit > Compress
  Graph Texture on the selected `Graph_texture`; MCP `compress_graph_texture`)
  compresses one graph, shown or not, until its next bake or a change of the
  scene's bake format. A shown one keeps its uncompressed bakes as well.

- **Prepared run**: always native compressed, whatever the scene says. An
  uncompressed bake with a key leaves the GPU without a stored copy, also when
  no cache file can be written: what needs it again bakes it.

`Scene_settings::graph_bake_block_family` (Properties "Compressed Bake
Family", MCP `set_scene_settings`) chooses the block family of the compressed
bakes: `automatic` (the default), `bc` or `astc_4x4`. `resolve_block_family()`
(`texture_graph/block_family.hpp`) maps it to what the device samples:

| Choice | Device samples both | Only BC | Only ASTC 4x4 | Neither |
|---|---|---|---|---|
| `automatic` | BC | BC | ASTC 4x4 | none |
| `bc` | BC | BC | ASTC 4x4 | none |
| `astc_4x4` | ASTC 4x4 | BC | ASTC 4x4 | none |

- The row edits the stored choice on every device. On a device that samples one
  family or none, the read-only row "Device Bake Family" below names what is
  used; "Device Bake Encoder" does so on a backend without a GPU encoder.
- A change (`Texture_graph_baker::on_bake_family_changed()`) requests a format
  update of each graph: one compressed in another family binds its
  uncompressed bakes again, then takes the stored blocks of the new family or
  encodes them. A graph the compress command compressed stays compressed, in
  the new family.
- An editor asset holds the items of both families side by side once a save
  has stored each; Drop Unreferenced keeps those of the resolved family.
- An Export takes the family of its target, not the scene's.
- MCP `get_texture_graph_memory` reports `sampled_block_families` and, per
  graph, the resolved `block_family`.

`Scene_settings::graph_bake_encoder` (Properties "Compressed Bake Encoder",
MCP `set_scene_settings`) chooses the encoder of the compressed bakes:

- `gpu` (the default): the GPU encoder where the graphics backend has one that
  writes the format and the source, else the CPU encoder ("Compressed bakes").
- `cpu`: the CPU encoder on every backend.

A `Graph_texture` takes the choice of its scene
(`Graph_texture::get_bake_encoder()`), `gpu` without one.

- The item key names the choice, not the encoder that ran: a scene finds its
  stored blocks on another backend, and the items of both choices lie side by
  side. Drop Unreferenced keeps those of the scene's choice.
- A change (`Texture_graph_baker::on_bake_encoder_changed()`) acts as a change
  of the family does: each compressed graph leaves its compression and takes
  the stored blocks of the new choice or encodes them.
- The store task and an Export encode with the choice too.
- On a backend without a GPU block encoder (OpenGL) the row is disabled and
  shows `CPU`; its tooltip names the stored choice, which a save keeps and
  the keys name.
- `get_texture_graph_memory` reports `gpu_block_encoder` and, per graph,
  `bake_encoder`. The log names what ran: each "Texture graph compression:
  '...' as <format> (<slot>, <source>)" line has `gpu`, `cpu`, `gpu then cpu`
  (a GPU encode failed mid chain) or `stored`, and the store task and an
  Export log an "encoded as" line per bake they encode.

The format follows events: a bake, a load, a store that finished, the window's
graph, the property. Each calls `Texture_graph_baker::request_format_update()`,
and `update()` serves one graph per frame, one without a pending bake.
`get_async_status` counts the waiting ones.

What needs a released bake gets it from the editor asset: a change of an
output node's material or scene and a change of the slots a `Graph_texture` is
bound to upload it again (`Texture_graph_baker::restore_uncompressed()`), a
save to another file and an Export read its pixels (`read_bake_source()`). A
load in `native_compressed` uploads the compressed versions alone. Where the
stored copy cannot be read, or a Drop removed it, the graph bakes again.

## Compressed bakes

A compressed version is bound until the output node has baked again: an edit
renders, then the node drops its compressed textures, binds the uncompressed
bakes and restores the material settings the compression changed; a render
that fails or waits for a program keeps what the materials show. A change of
an output node's material or scene drops it too, against the old material and
library, before the change, and so does a change of a `Graph_texture`'s users
that changes the slot kind or the channels the copy was made for; another
material bound to the same slot kind shares the copy and gets its layout.
`add_user()` / `remove_user()` run from `Material`'s copy, assignment and
destructor, so they only record the change under a mutex;
`evaluate_and_render()` acts on it on the main thread, after the graph's
bakes.

A compression takes the stored blocks of a bake where the editor asset holds
them, else reads the bake back to host pixels
(`Texture_renderer::read_level_0()`, a self-contained submit and wait) and
queues an encode job ("Encode jobs"), so it
runs where the frames that recorded the bakes were submitted: the start of
`Texture_graph_baker::update()`, the MCP dispatch, which precedes the frame's
bakes, and an `Imgui_windows::queue()` entry, which runs at the start of the
next frame (the menu command queues one). Before the readback
it joins the render phase in flight (`App_context::join_render_phase`), as
the texture graph exports do. A graph with a bake
pending (`Graph_texture::has_pending_bake()`: an evaluation, an output
node's render or its program, or an iteration run in progress) is not
compressed: the command
reports "bake pending". The pixels go to the encoder as host pixels
(`encode_bake()`, which hands them to `reduce_rgba8_image()`), never as a
texture source: the two channel layouts are rearranged on the host. A bake is in its slot's
format (`get_bake_format()`: sRGB for the color slots, UNORM for the data
slots; `doc/editor/texture_graph.md` "Color encoding"), so the encoder takes
its codes as stored; a bake in another format is left uncompressed with a
warning. `encode_bake()` encodes the full mip chain, the same levels an
Export writes, and the chain is uploaded into a new texture
(`Texture_renderer::make_texture()`). The levels are resampled on the CPU
from level 0 (`erhe::graphics::reduce_rgba8_image()`, `doc/erhe/graphics.md`
"Image reduction") with the slot's `get_bake_mip_filtering()`: wrap on
both axes, since the bakes tile (`Mip_edge` has to equal the address mode the
bake is sampled with); the normal slot is a unit vector bake
(`Mip_content::unit_vector_xy`, "The normal slot"); the sRGB slots are
filtered in linear light, and "The mip settings" choose the filters.
`c_bake_encode_recipe_version` versions these bytes: a change to the filter
gives every compressed store item and Export item a new key.

The slot a bake feeds decides its format and layout through
`get_bake_slot_policy()` (`texture_graph/bake_compression.hpp`), the one place
that names block formats (decision D2 of
`doc/plans/mango_texture_compression.md`). The block family of "Bake format"
(BC or ASTC 4x4) picks the column:

| Slot | BC | ASTC | Layout | Material setting |
|---|---|---|---|---|
| Base color, emissive | BC7 sRGB | ASTC 4x4 sRGB | RGB + alpha, the codes of the srgb8 bake as stored | - |
| Normal | BC5 | ASTC 4x4 | X in R, Y in G, B zero | normal map encoding two channel RG, handedness kept |
| Metallic-roughness | BC5 | ASTC 4x4 | metallic in R, roughness in G, B zero | metallic channel R, roughness channel G |
| Occlusion | BC4 | ASTC 4x4 | occlusion in R, G and B | occlusion channel R |

The two channel sources are read from the channels the material reads before
the change (the Material output node's ORM bake: roughness G, metallic B,
occlusion R). An ASTC target whose source has alpha below one is encoded on
the CPU (`reduce_rgba8_image`), since the GPU ASTC encoders write no alpha.

Where no GPU encoder writes the ASTC blocks (the encoder choice `cpu`, a
source with alpha, OpenGL, a failed GPU encode), the CPU astc-encoder takes
one config per slot layout (`Image_reduction::cpu_astc_effort`, `doc/erhe/graphics.md` "Encoding"): the
two channel slots (normal, metallic-roughness) `medium_dual_plane`, the others
`medium` (the user's ruling of 2026-12-13: dual plane for two channel
textures, not for base color). Plain `medium` quits on a smooth two channel
image after one plane (its 52.9 dB target) and writes dual plane blocks for 7 %
of a 2048 field, 54.4 dB; `medium_dual_plane` writes 79 % and reaches 59.3 dB,
at 4.1 s a chain in Release on one thread against 0.6 s.

- The Material output node compresses each of its bakes that its assigned
  material's slot holds, and binds the compressed texture into that slot.
- The Output node compresses its bake for the kind of material slot bound to
  its `Graph_texture` (base color when none is bound) and exposes it through
  `get_referenced_texture()`, announced with
  `notify_referenced_texture_changed()`. A graph bound to slots of different
  kinds, or to materials that read different channels, stays uncompressed.
- A compressed texture is a content-library texture without
  `Item_flags::show_in_ui`, like the bake it replaces.
- Under the encoder choice `gpu`, a format the GPU block compressor does not
  encode (all on OpenGL, none on Vulkan, Metal and Metal 4; `doc/erhe/graphics.md` "GPU block compressor") is
  encoded by the CPU encoders. A device that samples
  neither family (`none`) leaves the bakes uncompressed, and the command
  reports so.
- Each output node keeps, per material, the settings its compression of each
  slot changed (`Material_layout_snapshot`, only those of the slot), so two
  nodes compressing different slots of one material restore only their own,
  and a save writes the uncompressed layout ("Saving and Export").

The encoding is `make_bake_layout_pixels()` (the bake in its slot's layout)
and `encode_bake()` (under the encoder choice `gpu` the GPU compressor where
the backend has one that writes the format, else the CPU encoders), which the encode
jobs, the store task and an Export share.

### Encode jobs

An encode job (`Bake_encode_job`, `texture_graph/bake_encode_jobs.hpp`) is one
slot's encode of one bake. It owns its layout pixels (`Bake_layout_pixels`)
and holds no texture, so a background worker runs it and any thread may drop
the last reference. `Bake_encode_jobs` holds the jobs of the editor, keyed by
`make_bake_encode_key()`: the bake serial of the node's render, the slot's
`Bake_use` (with the encoder choice) and the block family. A job of an older
bake, another family or another choice therefore never matches a later request.

`Bake_compressor::find_blocks()` of each slot takes the blocks of a finished
job, else the stored blocks, else reads the bake back, makes the layout pixels
and queues a job on `App_context::background_executor`. The readback, the
layout and the install run on the main thread; only `encode_bake()` runs on a
worker. A job that finishes enqueues a call on `Scene_commit_queue`; once
every job of its graph is done that call requests one format update, whose
`compress()` finds the blocks and uploads them.

- **A node's slots change together**: a node binds none of its compressed
  textures until no slot of it is pending, so the material layout never
  changes for one slot alone.
- **Limit**: a graph starts jobs only while the layout pixels alive in jobs
  are below 128 MiB (`c_encode_budget_bytes`), a graph that has jobs always
  excepted; the format update of another graph waits (it counts in
  `get_encode_graph_count()`) until a job finishes. One graph may exceed the
  limit.
- **The compress command** (`Texture_graph_baker::compress_graph_texture()`)
  ignores the limit and waits: `Bake_encode_jobs::finish()` runs on the
  calling thread every job no worker has started, one after the other, then
  waits for those that run on workers, and the command reports from the
  blocks. Workers take jobs meanwhile, and no job runs twice.
- **Sharing with a store**: the store task takes the blocks of the jobs in
  flight for a bake it stores (`Shared_encode`) instead of encoding them
  again, and finishes them as the command does, on its worker.
- **Drops**: each compression keeps the jobs its nodes still need and drops
  the rest, so a removed node, an edit that bakes again, a switch of the block
  family or the encoder or a switch to uncompressed drops the jobs
  concerned. A scene close (`Texture_graph_baker::on_close_scene()`) drops those of its graphs. A job
  that has not started never runs; one that runs finishes and its blocks are
  dropped.
- **Quitting**: `stop_encode_jobs()` runs in the shutdown order of
  `doc/editor/editor.md` "Worker executors" and drops every job, one a store
  holds included: none starts from then on, and the baker's destructor waits
  for the encodes that run.
- **Reporting**: MCP `get_async_status` `texture_encodes` counts the graphs
  with jobs and those waiting for the limit; `idle` waits for them
  (`App_context::is_idle()`). They are not part of `is_scene_load_in_flight()`,
  which turns off hover and delays saves.

### The mip settings

Each output node carries a `Bake_mip_settings`: one `Bake_mip_choice` (filter,
`lobes`, `kaiser_alpha`; `doc/erhe/graphics.md` "Filters") per
`Bake_filter_class`, not per slot, since `metallic_roughness` and `occlusion`
are one texture (`c_orm_bake`) and base color and emissive have no reason to
differ:

| Class | Slots | Default | Why |
|---|---|---|---|
| color | base color, emissive | lanczos, 3 lobes | the sharpest levels, ringing clamped |
| normal | normal | lanczos, 3 lobes | lowest alias gain of the set; 3 degrees of tilt only beside hard creases |
| data | ORM, occlusion | box | packed channels never over- or undershoot |

The Material output node shows the rows "Color mips", "Normal mips" and
"Data mips" (an enum combo, and sliders for `lobes` (lanczos, kaiser) and
`kaiser alpha` (kaiser), rounded to 0.01) and the Output node those of the
classes of the slots bound to its `Graph_texture`. The JSON is the object
`"mip_filter": {"color": {...}, "normal": ..., "data": ...}` with `"filter"`,
`"lobes"` and `"kaiser_alpha"`; `read_parameters()` takes each key that is
present, clamps and rounds it, and a file without the object keeps the
defaults. The widgets are the change site: a combo when it returns true, a
slider at `IsItemDeactivatedAfterEdit()` (one encode per drag), each calling
`leave_compression()` and `mark_dirty()` with no undo entry (as a Material
change does); the render keys are unchanged, so the bake comes from the store
and the compression pass encodes it under the new block key. The settings act
where `encode_bake()` runs, compressed bakes and Export; an uncompressed bake
keeps the levels its render target generates.

The block key carries the choice (`Bake_use::mip`, `Graph_bake_block_key_inputs`
and, for Export, `Texture_key_inputs`: `mip_filter`, `mip_lobes`,
`mip_kaiser_alpha`), written by `make_bake_mip_key()`, which zeroes a
parameter the filter does not read, so box at 2 and at 3 lobes share an item.
Two nodes of one scene may differ, and each setting commit leaves one block
item per slot in the scene's container. The render key (`Bake_key_hasher`) and
`Bake_layout_hash` do not change by a filter.

### The normal slot

`make_bake_layout_pixels()` copies R, G and B of the normal bake and writes
alpha 255; `encode_bake()` filters the XYZ levels, normalizes each and writes
X and Y (`doc/erhe/graphics.md` "Image content"), so the block encoders see
(X, Y, 0, 255) and a level is `normalize(filter^n(level 0))`. The Material
output node bakes unit vectors whatever its normal input is
(`doc/editor/texture_graph.md` "Material output"), but for the sign of Z.

A bake that is not three-channel XYZ is refused, from the pixels alone: a
texel fails when its decoded Z is below -2 / 255 (B under 126; a tangent-space
normal has `Z >= 0`) or its length is above `1 + 4 / 255` (an average of unit
vectors is never longer than one; a short one is a legitimate blend), and the
slot fails when more than 1 % of the texels do. It catches B = 0 and B = 1
with tilted X, Y. It misses a B that stays in [0.5, 1] under a total length
below one (a height in B over small tilts), which is filtered as XYZ and comes
out too flat. A refused slot is not compressed: the material keeps sampling the
uncompressed bake, since the two-channel filtering is the defect and a second
path would hide a graph that is not supported.

The refusal is reported once per bake by the compressor
(`log_textures` error "is not a three-channel normal bake", a
`Refused_bake` in `Bake_compression_report::refused`, and the reason under
the node's rows, kept with the bake serial so `compress()` skips a slot
refused for the current serial) and once by Export (`log_export`; the slot is
skipped and the rest of the export finishes). The store task reads a refused
normal bake back and checks it again at every save, with its log line; that
is intended (user, 2026-12-13). The store task writes no block item for it.

### Normal variance into roughness

The Material output node's "Normal to roughness" (`normal_variance_roughness`,
0 to 2, default 1, 0 off; JSON beside `"mip_filter"`) widens the levels below 0
of the compressed metallic-roughness bake by the spread of the linked
normal (`doc/erhe/graphics.md` "Normal variance into roughness"). Roughness is
G of the ORM bake, a different bake from the normal one, so the ORM encode
takes the level 0 pixels of the normal bake of the same node and bake serial
as a second input (the compressor a second readback, the store task a second
image captured with the task).

- `Bake_use::variance` (`Bake_variance_use`: the normal bake's key, the
  normal scale, the strength) is filled by `collect_bakes()` for the
  metallic-roughness use when the normal pin is linked, the strength is above
  0 and "Assign to material" is on; the occlusion use of the same bake has
  none. The Output node has no partner normal bake: it shows no row and
  widens nothing.
- While the roughness is widened the ORM bake holds the roughness the material
  has, and the material's roughness factor is 1: G is the linked roughness (or
  1) times the node's "Roughness". A factor below 1 on the material would cap
  what the widening can reach. The factor is an input of the composition, so
  the bake key covers it. Without widening G is the linked roughness and the
  factor is on the material.
- With occlusion, roughness and metallic all unlinked, the widened bake is a
  constant (1, 0.5, 1) bound to the metallic-roughness slot only, with
  material roughness 1 and metallic 0. Without that bake the material has
  roughness 0.5 and metallic 0, so level 0 keeps its look.
- A bake that goes with another roughness factor (the strength crossing 0, the
  normal linked or unlinked) is rendered into a new texture and bound together
  with its factor. Until it has rendered, the material keeps the former
  texture and factor, and so does any other holder of the former texture.
- An Export writes the pair the material has: the scaled texture with
  roughness factor 1. `texture_graph_export_material` writes the channels as
  linked, with the roughness unscaled and no constant ORM image.
- The block key and `Bake_layout_hash` add the variance (normal bake key,
  normal scale, strength) only when the use has one, so an unwidened ORM keeps
  its key.
- A prepared load that holds neither the widened blocks nor the normal's
  pixels bakes the node again. A use whose normal bake cannot be read is not
  compressed, with an error; a normal bake that is refused ("The normal slot")
  leaves the roughness as it is.
- A drag of "Normal scale" or "Roughness" bakes as it goes, like any edit of
  the graph, and a bake drops the compression; the graph is shown then, so
  nothing is encoded before it is hidden or compressed by the command.
  A material edited after the bake (normal scale, roughness factor, another
  texture coordinate transform) keeps the baked widening until the node bakes
  again, since the widening assumes the factors of the node and one transform
  for both textures.
- An assigned material with a linked normal and no ORM input gains one ORM bake
  and a bound metallic-roughness texture; turning "Assign to material" off
  drops both and gives it roughness 0.5 and metallic 0.

## Saving and Export

A bake has no image, so no save writes one: `collect_graph_bake_slots()`
(`texture_graph/graph_bake_export.hpp`) finds the material slots that sample
a bake - bound to a `Graph_texture`, or holding a bake (or its compressed
copy) of a Material output node - and the material's values with its bakes
uncompressed. A scene save and a Scene item of `graph_textures` `load` write
those slots empty and the material with that layout
(`Gltf_export_arguments::material_override`, `doc/erhe/gltf.md` "Material
overrides"); the graph textures and their bindings rebuild the slots at
load. A Scene item of `graph_textures` `prepare` writes each
slot against a Texture item of the bake encoded to the target's block
family, with the policy's layout, and holds no graph texture
(`doc/editor/prepared_assets.md` "Graph textures").

## Persistence

Materials round-trip through the companion glTF of a scene bundle, and glTF
cannot express "sourced from graph texture X", so the binding is persisted
editor-side in `scene.json`: a codegen struct records
`{material_name, slot, graph_texture_name}` per bound slot. On load, after the
materials and the `Graph_texture` assets have been reconstructed, each binding
is resolved by name and sets the slot's texture reference, degrading to a
`log_parsers->warn` and a skip when either side is missing - the established
graceful-degradation contract.

The asset itself is serialized following the physics-asset model: file-local
ids, orphan preservation through `get_all<Graph_texture>()`, and the graph
stored in the texture-graph JSON format.

The Output and Material output nodes bake into a scene: the scene hosting
their `Graph_texture` unless the node's scene picker chose another open
scene. Their `scene` parameter is empty for the hosting scene and names the
scene only for such a choice, so a loaded copy binds its bakes in the scene
it is loaded into, also while the scene it was saved from is open. An empty
`scene` in `read_parameters()` (load, undo, MCP) selects the hosting scene;
a name selects the open scene of that name and is ignored when none is
open. Files written before this rule store the hosting scene's name too,
which a load reads as a choice of that scene when one of that name is open.

## Verification

- `scripts/prepared_asset_verify.py --only-graph-textures` exports a Material
  output node's bakes under both `graph_textures` values
  (`doc/editor/prepared_assets.md` "Verification"), exports a graph of an image
  and one of a group file under `load`, and starts the prepared run
  of `load` repeatedly: the first start bakes and stores, the second bakes
  nothing, a shown graph bakes its uncompressed version, a lowered limit drops
  the least recently used items, and a damaged, a deleted and an unwritable
  cache file give the same render.
- `scripts/texture_graph_smoke_test.py` creates and selects a named
  `Graph_texture` per section and threads that selector through its mutation
  and query helpers, and it covers material binding and the save/reload round
  trip. Its `compression` section checks the compressed formats and material
  settings after `compress_graph_texture` and in a loaded scene set to
  `native_compressed`, the render
  against the uncompressed one, and the uncompressed state after an edit,
  after a change of the Material output node's material (the old material
  restored), after an edit of one of two Output graphs compressing two slots
  of one material (only its settings restored) and after binding a
  compressed graph to another slot kind.
  Its `residency` section checks that a hidden graph holds its bake alone,
  for buffers, groups and an iteration run that spans frames. Its `bake_key`
  section checks what changes a key and what does not, and that a saved and
  loaded graph keeps its keys; `editor_texture_graph_tests` `Bake_key.*`
  covers the hashing. Its `stored_bakes` section checks that a load takes the
  bakes from the editor asset with the pixels of the load that baked them,
  and the store after an edit, without the items and with damaged items. Its
  `bake_format` section switches the scene's property in both directions
  without a bake, and checks that one version is resident, also across a show
  and hide, an edit, a save, a load, a save to another file and a change of
  the material, and that a damaged stored copy makes the graph bake. The other sections show the window, since they read nodes' own textures.
- End-to-end over the in-editor MCP server on the headless Vulkan build: create
  a graph texture, edit it, bind a material slot, confirm the mesh renders the
  graph output (`capture_screenshot`), edit the graph again and see the render
  change, then save and reload and confirm it is still bound and rendering.
  `texture_graph_export_png` gives pixel-level assertions.

## Future work

- [plans/texture_graph_memory.md](../plans/texture_graph_memory.md) - the
  first and second start of a prepared run on the Quest.
- [plans/mango_texture_compression.md](../plans/mango_texture_compression.md) -
  the remaining steps of block-compressed bakes.
- [plans/metal_block_compression.md](../plans/metal_block_compression.md) -
  compressed bakes on the Metal backends.
