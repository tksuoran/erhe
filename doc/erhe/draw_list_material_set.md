# Draw list material set (material buffer + texture heap owned by Material_set)

Stability: stable

`Material_set` owns one slot space: the membership that says which materials
are members and at which slot, and the GPU objects - a material buffer and
texture heaps - written from it. A slot is a property of the set that issued
it, never of the material, which is what lets two scenes, two render paths and
a thumbnail preview render in one frame without disturbing each other.

Section 1 states the requirements, section 2 the design, section 3 the
verification, section 4 the standing risks and section 5 the reasons for the
shape of the design. The `R`, `D` and `V` labels are cited from source
comments.

## 1. Requirements

### Correctness

**R1 - A primitive renders with the material assigned to it.** In every pass,
whatever else rendered in the same frame, and whatever order the assignments
happened in.

**R2 - A cached material reference stays valid while its record can be drawn.**
*Draw-list renderer only.* Its primitive records are written once and consumed
on later frames, so whatever they name keeps meaning the same material until
the record is rewritten or dropped. The other paths write their records during
the pass that consumes them.

**R3 - Every material a pass can draw is ready before that pass runs.** The GPU
material state the pass binds covers every material any primitive it draws can
name, including a material assigned to a mesh *after* that mesh was registered,
and including a material no content library contains.

**R4 - Assigning a material is sufficient by itself.**
`Mesh::set_primitive_material()` leaves everything correct with no bookkeeping
at the call site, and no other API changes a primitive's material. Drag-drop,
the paint tool, the Properties picker, the MCP tool `assign_mesh_material` and
the material preview's per-thumbnail assignment all go through it.

**R5 - A material edit becomes visible without the editing code announcing it.**
Setting a property of a material, or re-baking a texture a material references,
changes what is rendered. Code that edits materials knows nothing about how
they reach the GPU.

**R6 - Scenes and render paths do not share slot numbering.** What one scene or
one path renders is unaffected by what another renders in the same frame.

### Compatibility and scope

**R7 - Every render path works, and stays independent of the draw-list
renderer.** The bucket path is a first-class fallback. A consumer with no scene
and no draw list can render materials.

**R8 - Rendering output does not depend on which path draws.** The two paths
render the same image on OpenGL (bindless and sampler-array paths), Vulkan,
Metal and Quest.

**R9 - Per-pass texture-heap bind/unbind.** `Texture_heap::unbind()` is
load-bearing: on the GL bindless path it makes handles non-resident and
`bind()` makes them resident again; on the sampler-array path unbind zero-binds
the heap's texture units.

### Performance

These three are what the **draw-list renderer** must meet. D9 gives both kinds
of set the same persistent storage, so the forward set gets the same treatment
without being required to.

**R10 - Material GPU state is written only when it has changed.** A frame in
which no material was added, removed or edited performs no material upload, no
texture-heap rebuild and no descriptor-set allocation.

**R11 - Per-frame material cost scales with materials and with changes, not with
passes.**

**R12 - Material capacity follows scene content.** A scene renders correctly
however many distinct materials it uses.

### Constraints from the rest of the editor

**R13 - Mesh registration may run on a worker thread.**
`Scene_root::register_mesh` does during an async glTF load, so whatever tracks
materials tolerates being reached from one, while the effects land on the main
thread.

**R14 - Materials and their slots are released when nothing references them.**
Repeated thumbnail rendering, which assigns a different material to the same
mesh several times per frame, accumulates neither slots nor strong references.

**R15 - A texture handle a record names resolves correctly for as long as that
record can be drawn.** A handle is only meaningful in the heap it was allocated
from, so heap contents and record contents stay in step.

### Verification

**R16 - The membership and slot logic is testable without a window or a real
GPU**, and an automated regression test inspects what a cached record resolved
to rather than what the material says.

Material *assignment* is undoable separately, through
`Mesh_material_assign_operation`; nothing in this document depends on that.

## 2. Design

### D0 - `Material_set`, and two of them per root

**One object owns the material state.** Every `Material_buffer`, and every
`Texture_heap` that backs the texture references written into one, belongs to
exactly one `Material_set`, and nothing else creates, writes or resets either.
The heaps of `Imgui_renderer`, `Text_renderer`, `Texel_renderer`,
`Post_processing` and power_deluxe' `Tile_renderer` hold no material textures and
are outside this rule.

A `Material` may be a member of any number of sets at once, and its slot, its
buffer record and its heap entry are per set. Two sets holding the same
`Material` are fully independent, which is how R6 is met, and with it R1.
`Material` has no slot field; a slot is obtained by lookup in a set.

**Its dependencies are the material layer alone.** `material_set.hpp` names
`erhe::primitive::Material`, `erhe_graphics` types and `Material_interface`,
and the dependency arrow runs `Draw_list_scene` -> `Material_set`. This lets
the bucket path bind materials without naming a draw-list type (D5), lets a
consumer with no scene use materials (R7), and makes the material half testable
against a bare device (V2).

**The two render paths get two independent sets.**

| | **Forward set** | **Draw-list set** |
| --- | --- | --- |
| Owned by | `Scene_root` | `Draw_list_scene` |
| Exists for | every scene root | only roots that render through draw lists |
| Feeds | `Forward_renderer`, the bucket path of `Shadow_renderer`, `Ddgi_renderer`, `Radiance_cascades_renderer`, `Ray_trace_renderer` and `Id_renderer` | `Draw_list_renderer` and the draw-list path of `Shadow_renderer` |
| Records naming its slots | written for one frame's pass and consumed by that pass | cached in the draw lists, consumed on later frames |
| Slot stability | holds trivially | **required** - R2 |
| Membership sources | content library + object references counted by `Scene_root`'s mesh hooks (D1c) | content library + draw-list object references (D1a) |

`Scene_root::get_material_set()` returns the forward set;
`Draw_list_scene::get_material_set()` returns the draw-list set. The same
`Material` normally holds a *different* slot in each, and every code path
resolves a material through the set it binds. A pass has to agree with itself
only, so the two slot spaces stay separate. One shared set would impose the
cached-record obligations of the draw-list set on a path without cached
records, and would couple two lifetimes, one of them of an object that may not
exist.

**A draw-list set exists exactly where draw-list rendering is used.** The
preview roots have no `Draw_list_scene`: they render through the bucket path
against their forward set, whose object references make their per-thumbnail
material reassignment correct (D1c).

*Consumers outside any scene* own a `Material_set` directly: the BRDF slice
window (`brdf_slice.cpp`), the standalone example (`src/example/example.cpp`)
and the shared empty set (D8). Their membership comes entirely from
`sync_library()`.

### D1 - `Material_slot`: refcounted membership

A material belongs to a set while anything references it *in that set* (R3),
rather than because a caller passed it in a list. Slots live in a free-listed
vector. `Material_slot_id::index` **is** the GPU slot; `generation` detects use
after the slot was freed and reused. A live slot holds a strong reference to
its material.

A slot has three reference sources, kept apart because they reconcile
differently:

- `in_library` - the content library. It is regenerated whole, so
  `sync_library()` reconciles it by diff. Counting it would leak: every
  material ever previewed would hold a slot for the session.
- `use_count` - objects. They arrive and depart with object lifetimes, so they
  are counted.
- `layer_use_count` - the layer lists of other members
  (`doc/erhe/scene_renderer.md` "Layer materials in a material set").

The slot is freed when no source holds it. Freeing bumps the generation and
puts the slot on the free list. A stale cached record cannot name the reused
slot, because a record's material holds a reference for as long as the record
exists (R2). Slots are sparse; the GPU write walks slot order and zero-fills
holes. The first two slots are reserved for primitives without a material:
`default_material_slot_index` and `vertex_colored_default_material_slot_index`.

**Every mutator is non-const and every lookup is const.** A record writer is
handed a `const Material_set*` and can only look slots up (R4).

A caller that can run on a worker thread enqueues
(`enqueue_object_materials()`, `enqueue_release_object()`), and
`flush_pending()` applies on the main thread (R13). `Draw_list_scene` runs
inside its own main-thread flush and calls the mutators directly.

### D1a - One refcount site, before any record write

Object references are taken in the membership hooks, ahead of every record
write (R3). `Draw_list_scene::sync_object_materials()` recomputes the object's
material list from its current primitives and applies the **difference**, so a
material in both the old and the new list keeps a positive count throughout.
`Draw_list_object::material_slots` holds the resulting `Material_slot_id`s.

| Site | Order |
| --- | --- |
| `register_object` | `sync_object_materials` **before** `add_entries` |
| `rebuild_all` | `sync_object_materials` **before** `add_entries` |
| `refresh_object_records` | `sync_object_materials` **after** the early return for a lost node and before the record rewrite: syncing earlier would release a dropped material while the old records still name it |
| `unregister_object` | `release_object_materials` |

`write_slot_fields()` then resolves a primitive's material against the object's
own `material_slots`, a short scan and not a lookup in the set. A miss means
that R3 was violated for a registered object, and `ERHE_VERIFY` ends the
program: rendering the wrong material silently is the class of bug this design
exists to eliminate. The verify also guards `write_object_gpu_slots()`, which
`publish()` calls when the joint slot of a skin moved: it rewrites slot fields
from the *live* primitives while the references came from the last sync.

### D1b - Lifetime

Releasing the last reference to an entry drops the set's strong reference. For
a material removed from the library while meshes still use it, that happens when
the last object is unregistered or repainted. A release can destroy the
`Material` while the set iterates, so the set finishes every read of an entry's
material before it clears that entry's `shared_ptr`.

### D1c - Where each set's object references come from

**The forward set - `Scene_root`'s mesh hooks.** `register_mesh`,
`unregister_mesh`, `on_mesh_material_changed`, `on_mesh_primitives_changed` and
`on_mesh_primitive_data_changed` are where every mutation of a mesh's materials
arrives. Each enqueues the mesh's current material list
(`Scene_root::enqueue_mesh_materials()`) or its release, and the flush applies
the diff against the list the mesh contributed last (R14).

A mesh that a composition pass can render is attached to a node and registered
with its root, so its materials are referenced in the forward set before any
pass can name them. This is also what makes the preview roots correct:
`Material_preview` assigns a different material to its registered sphere on
every call, which the content library alone does not cover (section 5).

**The draw-list set - draw-list object registration**, D1a. A material used by
a mesh in a root with a draw list is referenced twice, in two sets.

**The two record writers differ on a lookup miss.** The draw-list writer
verifies (D1a). `Primitive_buffer`, on the bucket path, writes slot 0, the
default material. That path can legitimately be handed a material the set has
yet to see: the references are enqueued, while `Scene::register_mesh` files the
mesh into its layer at once, so a mesh created after the frame's flush is
visible one frame before its materials are referenced.

### D1d - A rebuild is enqueued

Slot assignment is ahead of every record writer only while no rebuild runs in
the middle of a frame. `set_exclude_unlit_from_shadows()` and
`set_shadow_tint()` change how entries are classified; they set the value and
enqueue the rebuild (`enqueue_rebuild_all()`). The next `flush_pending()`
performs it, ahead of its queued register / unregister / refresh operations and
before that frame's material set update.

### D2 - The GPU half

`Material_set::update()` runs once per frame, after `sync_library()` and
`flush_pending()` have settled membership and before the frame's first `bind()`.
When anything changed (D10) it writes a complete copy of the records and
repopulates a texture heap; either way it publishes the copy and the heap that
the caller's frame binds (D9).
`invalidate()` forces the next update to rewrite, for changes no material's
serial can see (device loss).

`Material_buffer` writes the records into a span the set supplies, in slot
order. Its fallback sampler, for texture slots without one, is distinct from
the texture heap's fallback pair (D3).

Heap and buffer are reset and rewritten together, in the one place either is
rewritten (R15). The record writer is the only populator of the scene
renderer's heaps. `Light_buffer` binds fixed reserved slots of the same bind
group through `Command_encoder::set_sampled_image()` and not through
`Texture_heap::allocate()`, so shadow, lightmap and DDGI samplers are bound per
pass, independent of the heap's persistence.

A set made without a create info is membership-only: `has_gpu()` is false and
`update()` / `bind()` are not available. V1 and the deviceless editor
configurations use that.

### D2a - `max_textures`

Meaningful on **Vulkan only**, where it is a hard limit: it sizes the variable
descriptor count of a set and the slots the heap hands out. The descriptor set
*layout* always has the device's `Device_info::texture_heap_size` (at most
`max_texture_heap_size`), because a set allocated from a layout with another
descriptor count is not compatible with the pipeline layout. OpenGL, Metal and
the null device ignore the parameter.

`Material_set_factory::make_create_info()` gives the full heap to the sets of
roots that render content, 256 to the previews and the BRDF slice, and 1 to the
empty set.

### D2b - Vulkan descriptor-set recycling keys on last *use*

`Texture_heap_impl::acquire_descriptor_set()` recycles a set whose frame the GPU
has retired. A persistent heap stays bound for hundreds of frames, so `bind()`
refreshes the frame of the current entry and `acquire_descriptor_set()` skips
the current entry. Stamping only at the acquire would recycle a set that frames
in flight still read. D9 applies the same rule to the buffer copies.

### D3 - Construction

`Material_set_create_info` carries the device, the `Material_interface` and the
`Bind_group_layout` of `Program_interface`, a shared fallback texture and
sampler, `max_textures` (D2a) and the initial material count, from which the
buffer grows on demand.

`Material_set_factory` (`src/editor/renderers/material_set_factory.hpp`) owns
the fallback pair and the shared empty set (D8), and hands out the create
infos. `Editor` constructs it before the construction taskflow and publishes it
into `App_context` at once, because the scene roots and the previews, which
that taskflow builds, need a GPU-backed set in their constructors.

`Draw_list_scene_create_info` carries the create info of the draw-list set
(`Draw_list_scene_dependencies`). `Draw_list_scene` declares its set before its
objects, which hold slot ids into it.

### D4 - `Scene_root`

`Scene_root` owns the forward set as a member and feeds it (D1c).
`get_draw_list_scene()` leads to the draw-list set. The accessors stay
distinct, so a call site chooses by the path it is on. Per-root granularity is
right for the forward set because every pass takes its meshes and its materials
from one root.

### D5 - Renderers bind a set they are handed

One `Forward_renderer` renders every scene, preview and the BRDF slice. A
material buffer owned by it would be shared by scenes that do not share a slot
space: "slot 7" would mean different materials depending on which pass wrote
last, and the buffer could not outlive a pass (R10). So the buffer belongs to
what defines the slot space, and **no renderer owns, creates, updates or resets
a set**. Each is handed one already updated for the frame, binds it and looks
slots up in it. `Base_render_parameters::material_source` names it; null
selects the shared empty set (D8), which `Scene_pass_resources` and
`Shadow_renderer` take at construction.

| Renderer | Path | Which set |
| --- | --- | --- |
| `Draw_list_renderer` | draw list | the set of the `Draw_list_scene` in its parameters; an `ERHE_VERIFY` pins `material_source` to it |
| `Forward_renderer` | bucket | the root's forward set |
| `Shadow_renderer` | both | the set of the path the light takes, chosen by `Shadow_render_node` |
| `Ddgi_renderer`, `Radiance_cascades_renderer`, `Ray_trace_renderer`, `Scene_tlas` | compute | the root's forward set |
| `Id_renderer` | bucket | the root's forward set, in `Id_renderer::Prepare_parameters::material_set`: the id records name its slots, and the alpha-tested buckets read materials (`doc/editor/renderers.md`) |

A frame over one root binds both of its sets, in different passes; every
comparison of slots stays within one set.

**Material GPU state is the one exception to R8a** of
`doc/erhe/draw_list_renderer.md`, which keeps the per-pass Camera / Light /
Joint update and bind with the renderer. Joint slots are assigned once per
frame by the pose capture, so an entry keeps a stable skin reference and the
slot is read at upload time.

The heap bind stays after the light buffer's `set_sampled_image()` calls.

### D6 - Flush and update scheduling

At the end of `frame_prepare_phase()` (M2), before the first pass that binds
(the DDGI tick and the rendergraph of the render phase, where XR renders too).
The update records into the upload command buffer, whose GPU work completes
before the frame command buffer's starts (`doc/editor/editor.md` "Frame phases
and the render thread").

1. `App_scenes::flush_draw_lists()` writes the draw-list records and takes the
   object references of the draw-list sets. The update runs after it, so the
   copy covers every slot a record can name (R3).
2. `App_scenes::update_material_sets()`, for every root, on the main thread and
   without `m_mutex`:
   a. `Scene_root::sync_library_materials()`: nothing unless a material entered
      or left the root's hierarchy, else `sync_library()` on each of its sets;
   b. `flush_pending()` on the forward set;
   c. `update()` on the forward set, then on the draw-list set if the root has
      one.
3. `Material_set_factory::update_empty_material_set()` publishes the empty set,
   at the start of the phase.

**Preview roots run their own schedule.** They render several times per frame
with a different material each time, so `Scene_preview::update_material_set()`
does sync, flush and update at each render entry point, after the mesh's
material was assigned. The flush is load-bearing: the assignment enqueues its
reference. These sets write on nearly every update, which grows the buffer
when a frame writes more often than there are free copies (D9).

**The BRDF slice window** syncs its one material and updates in
`Brdf_slice_rendergraph_node::prepare_rendergraph_node`. **The example** syncs
its library once and updates in its own loop.

### D7 - Shader-variant identity stays in the draw-list layer

`Draw_list_scene` keeps, per watched material, the hash of the shader key a
material derives and the change serial it was derived at (`Material_identity`).
It is a partitioning concern, so `Material_slot` does not carry it.
`check_material_changes()` runs in `flush_pending()`, derives the hash again
only where the serial moved, and re-registers every object using a material
whose hash changed. A change of content alone only dirties the set.

### D8 - The shared empty set

A single `Material_set` without materials, owned by `Material_set_factory`. It
exists for the texture heap: a pass without materials still has to bind one,
and a heap of its own per such pass would add descriptor-set pools for empty
content. The grid / sky branch of `Composition_pass` and the full-screen
triangle of the depth visualization window bind it, through a null
`material_source`.

### D9 - `Multi_copy_buffer`: the persistent storage (R10)

`erhe::graphics::Multi_copy_buffer` holds N complete copies of one payload. A
copy is written only when the owner has something new to say; every other frame
binds the copy that is already current. `begin_write()` hands out a copy that no
unretired frame reads, `commit()` makes it current, `publish()` names the
current copy as the one the caller's device frame binds, and `bind()` binds it.

**`publish()` stamps the copy every frame**, not only `commit()`. A copy
committed once and then bound for two hundred frames is in use on each of them.

**Frames in flight on two threads.** The device frame index is role-keyed
(`Device::get_frame_index()`): the main thread prepares frame F + 1 while the
render thread records frame F (`doc/editor/render_thread.md` section 2.1). The
copy a frame binds is decided when the frame is prepared: `publish()` writes
the frame's entry in a table indexed by frame % frames in flight, and `bind()`
reads that entry alone. `Material_set` publishes the texture heap with the
copy: each written copy has a heap of its own, from a pool that grows to the
same high-water mark, so a heap that a frame in flight binds is never reset
under it.

**Sizing.** `Device::get_number_of_frames_in_flight() + 1` copies: at most F
frames are unretired and each was published one copy, so one more leaves a free
one for an owner that writes once per frame.

**Growth** (R12). A write that is larger than a copy, or that finds every other
copy in use, takes a new allocation. The old one is destroyed once
`Device::is_frame_completed()` passes the last frame that bound it. Growing
instead of stalling matters because the backends answer "is this frame
retired?" conservatively. Nothing is copied forward, since every write is a
complete payload. The shader declares `materials` as an unsized array, so
`Material_interface::max_material_count` is no limit on a set.

**It is no `Ring_buffer_client`.** The device's ring buffers are shared per
`Buffer_target` and circular: a range held for hundreds of frames would stall
reclamation behind it.

**It does not write through `Buffer::begin_write()`**, which returns the map of
the whole buffer on the persistently mapped path. It writes through
`Buffer::get_map().subspan()` where there is a map, and through a staging block
and `upload_sub_data()` where there is none.

### D10 - Invalidation (R5)

`update()` writes a new copy when any of these holds:

1. construction or `invalidate()`;
2. a slot was assigned or freed since the last update. The edge is exact: the
   mutators set it only when they changed an entry's liveness;
3. a live material's change serial differs from the one recorded at the slot's
   last write.

`Material::get_change_serial()` advances on every change of a record input: any
property of the material (a local, style, inherited or default change), its
layer list and other runtime state, and a texture graph bake that lands a new
texture behind a slot's `Texture_reference`. `Material::get_data()` is const,
so no writer can pass the serial by. A clean frame costs one integer compare
per live slot.

`Material_record_inputs` (`material_buffer.hpp`) is every value one record is
written from. `gather_material_record_inputs()` builds it and the record writer
reads nothing else.

An edit made after the frame's update is visible on the next frame.

### D11 - How `set_primitive_material` reaches the set (R4)

`Mesh::set_primitive_material` returns early when the material is unchanged,
writes the primitive and calls `Scene_host::on_mesh_material_changed`.
`Scene_root::on_mesh_material_changed` fans out to both sets: it enqueues the
mesh's material list for the forward set (D1c) and
`Draw_list_scene::enqueue_material_update()` for the draw-list set.

At the flush, `try_material_slot_update()` classifies the object's entries
again. When every entry still belongs to the draw list it occupies, only the
materials are synced and the slot fields of the existing records rewritten;
otherwise the object is re-registered. It compares the whole key and not only
the fields a material can move, because an entry left in the wrong draw list is
a wrong pipeline.

`set_primitive_material` and `set_primitive_lightmap_uv_scale_offset` are the
only writers of a `Mesh_primitive` field. Readers use the const
`get_primitives()`.

## 3. Verification

### V1 - `Material_set` membership

`src/erhe/scene_renderer/test/test_material_set.cpp` (`erhe_scene_renderer_tests`)
runs on a membership-only set: no device, no scene, no draw list (R16). It
covers the reserved slots, slot order and stability, two independent sets,
lookups that never assign, the reference sources, slot reuse with a new
generation, the exact dirty edge, the enqueued path, the list diff and layer
materials.

### V2 - `Material_set` on a device

`test_material_set_gpu.cpp` (`erhe_scene_renderer_gpu_tests`) reads records back
through a compute shader that binds the set as a pass does. It covers two sets
with one material, records that survive another set's update, stable slots,
materials present by an object reference only, clean updates that write
nothing, the edits that dirty a set (properties, texture slots, a re-baked
texture, membership, `invalidate()`), slot reuse, the default slots, a set used
alone (R7) and the tint caster serial.

### V3 - Regression test through a running editor

`Mcp_test.material_drag_to_second_mesh_uses_same_record_slot`
(`mcp/test/mcp_server_tests.cpp`) assigns one material to two meshes, in both
orders, with a rendered frame between the assignments. It reads the
`material_index` of each cached record through `get_draw_lists` and compares it
with `material_set_slot`, the material's slot in the scene's draw-list set. The
frame between the assignments is load-bearing: without it both records could be
wrong in the same way.

### V4 - Checks by hand

- Drag each value of the Properties material section and see that the viewport
  follows.
- Render a frame of a scene root that has both a pass on the draw lists and a
  pass that is not eligible for them, edit the material, and see that both
  passes change.
- With two scenes open, assign a material of one scene's library to a mesh of
  the other.
- Open the inventory and the hotbar: the preview sets stay at the materials
  they show.

### V5 - After a change of the design

A/B screenshots of a textured scene on both paths (R8), a run of the OpenGL
sampler-array (non-bindless) path, and `Material_set::get_write_count()`, which
stops increasing on a steady-state frame (R10, R11).

### V6 - `Multi_copy_buffer`

`src/erhe/graphics/test/test_multi_copy_buffer.cpp` (`erhe_graphics_gpu_tests`)
covers the first commit, clean frames, the choice of the copy, the stamping
rule, recycling, growth and the lifetime of a superseded allocation. Each
assertion is about what the GPU read.

## 4. Risks

- **A call site can take the wrong set.** The two accessors return the same
  type. The `ERHE_VERIFY` in `Draw_list_renderer` catches one direction; the
  bucket direction has no guard and would render wrong materials silently.
- **Every invalidation has to reach both sets of a root.** A material edit that
  dirties one set and not the other would update a mesh in one pass only. The
  serial compare runs per set, which is what makes this safe.
- **The persistent texture heap holds raw `Texture*` across frames.** The set's
  strong reference to each member `Material` bounds this: a material keeps its
  texture references alive.
- **OpenGL sampler-array path.** Handles are texture units, capped by
  `max_per_stage_descriptor_samplers`, and the record writer verifies that
  `allocate()` did not fail. A set holds the library plus object references,
  slightly more than one pass uses.
- **Device memory.** Each Vulkan heap allocates pools of descriptor sets of
  `max_textures`, and a root with a draw list has two sets. The buffer follows
  the membership; the heap is the fixed part, which is why small sets get a
  small `max_textures`.
- **`Device::is_frame_completed()`** may be conservative, which costs a grown
  allocation; an answer that is too early corrupts a frame in flight.

## 5. Why the design is shaped this way

### 5.1 A slot belongs to the set that issued it, never to the material

A slot field on the shared `Material`, rewritten by whichever material update
ran most recently, makes "slot 7" mean different materials in different passes
of one frame: the viewport passes the scene's library, the material preview a
library of one material, the BRDF slice a list of one. Such a design shows two
properties that generalize:

- **Order dependence is the signature of a shared mutable slot.** A material
  dragged onto two meshes shows on the first and not on the second, and the
  other order moves the failure to the other mesh.
- **Records written and consumed inside one pass hide the problem.** Only
  *cached* records go stale. The shared field motivates the scope of the design
  (R6), the cached record its urgency (R2).

### 5.2 The content library does not define membership

The library is populated at mesh *registration*, so assigning a material to a
registered mesh does not reach it. The material preview does exactly that on
every thumbnail. So membership is refcounted from several sources (D1), and the
assignment hook feeds it directly (R3, R4, D11).

### 5.3 Materials are near-static, so their GPU state is persistent

Rebuilding the buffer and the heap once per pass costs, for a few hundred
materials, a few hundred kilobytes of writes, as many `Texture_heap::allocate()`
searches and one descriptor set per pass, to reproduce bytes that are almost
always those of the frame before. With stable slots the contents are a function
of the membership and of each member's values, and both change rarely, so the
buffer is written when it is invalidated and bound again otherwise.

### 5.4 Trap

`erhe::graphics::Texture` **is itself a `Texture_reference`** that returns
itself, so a plain texture needs no wrapper; `Texture_reference` is abstract.

## Future work

- [plans/draw_list_renderer.md](../plans/draw_list_renderer.md): distinct types
  for the two sets, the per-pass buffers `Shadow_renderer` duplicates, and the
  verification still owed (V5, V6 on the null backend).
